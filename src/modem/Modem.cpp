#include "modem/Modem.h"

#include <atomic>
#include <cstdio>
#include <utility>
#include <stdexcept>
#include <string>
#include <vector>

#include "MinimalRealTimeHelper.h"
#include "MinimalTxRxThread.h"
#include "paCallbackData.h"
#include "pipeline_defines.h"
#include "pipeline_globals.h" // g_tx and endingTx, defined by the backend
#include "rade_api.h"
#include "rade_speech.h"
#include "rade_text.h"
#include "logging/ulog.h"

#include "util/Log.h"

// Set by the backend's TX thread once the end-of-over frame is queued.
extern std::atomic<bool> g_eoo_enqueued;

namespace fdve {

namespace {

int radeFlagsForMode(const std::string& mode)
{
    const int base = RADE_USE_C_ENCODER | RADE_USE_C_DECODER | RADE_VERBOSE_0;
    // FreeDV 3.0 and its backend carry RADE V2 only. A later waveform would
    // be added here as a new mode name.
    if (mode == "RADEV2") return base | RADE_MODE_V2;
    throw std::runtime_error("unsupported modem mode '" + mode + "' (supported: RADEV2)");
}

int fifoSamples(int sampleRate)
{
    return FIFO_SIZE * sampleRate / MS_TO_SEC;
}

} // namespace

struct Modem::Impl
{
    Params params;
    struct rade* rade = nullptr;
    rade_text_t radeText = nullptr;
    rade_speech_enc* speechEnc = nullptr;
    rade_speech_dec* speechDec = nullptr;
    paCallBackData fifos;
    std::unique_ptr<MinimalTxRxThread> txThread;
    std::unique_ptr<MinimalTxRxThread> rxThread;
    bool running = false;

    // The last decoded callsign. The backend calls onTextRx() on its
    // real-time audio thread, where locking or allocating is not allowed, so
    // the text goes into a fixed buffer guarded by a sequence counter: odd
    // while it is being written, even when complete. Readers retry until
    // they see the same even value before and after copying.
    static constexpr int kMaxCallsign = 32;
    char rxText[kMaxCallsign + 1] = {0};
    std::atomic<unsigned> rxSequence{0};

    static void onTextRx(rade_text_t, const char* text, int length, void* state)
    {
        auto self = static_cast<Impl*>(state);
        if (text == nullptr || length <= 0) return;
        if (length > kMaxCallsign) length = kMaxCallsign;
        const unsigned seq = self->rxSequence.load(std::memory_order_relaxed);
        self->rxSequence.store(seq + 1, std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_release);
        for (int i = 0; i < length; i++)
            std::atomic_ref<char>(self->rxText[i]).store(text[i], std::memory_order_relaxed);
        std::atomic_ref<char>(self->rxText[length]).store('\0', std::memory_order_relaxed);
        self->rxSequence.store(seq + 2, std::memory_order_release);
    }

    // Returns the callsign and how many have been decoded so far.
    std::pair<std::string, unsigned> readCallsign() const
    {
        for (;;)
        {
            const unsigned before = rxSequence.load(std::memory_order_acquire);
            if (before % 2 != 0) continue; // being written right now
            char copy[kMaxCallsign + 1];
            for (int i = 0; i <= kMaxCallsign; i++)
                copy[i] = std::atomic_ref<char>(const_cast<char&>(rxText[i])).load(std::memory_order_relaxed);
            std::atomic_thread_fence(std::memory_order_acquire);
            if (rxSequence.load(std::memory_order_relaxed) == before)
            {
                copy[kMaxCallsign] = '\0';
                return {copy, before / 2};
            }
        }
    }
};

Modem::Modem(const Params& params) : impl_(std::make_unique<Impl>())
{
    impl_->params = params;
    const int flags = radeFlagsForMode(params.mode);

    // The backend has its own logger. Give it the level from the config file.
    switch (logLevel())
    {
        case LogLevel::Debug: ulog_set_level(LOG_DEBUG); break;
        case LogLevel::Info: ulog_set_level(LOG_INFO); break;
        case LogLevel::Warn: ulog_set_level(LOG_WARN); break;
        case LogLevel::Error: ulog_set_level(LOG_ERROR); break;
    }

    rade_initialize();
    char modelFile[1] = {0}; // weights are compiled into librade
    impl_->rade = rade_open(modelFile, flags);
    if (impl_->rade == nullptr) throw std::runtime_error("rade_open failed");

    impl_->radeText = rade_text_create();
    rade_text_set_rx_callback(impl_->radeText, &Impl::onTextRx, impl_.get());

    // RADE V2 sends the callsign throughout the over, one bit per modem frame.
    if (!params.callsign.empty())
        rade_text_generate_tx_string(impl_->radeText, params.callsign.c_str(),
                                     static_cast<int>(params.callsign.size()));

    // Speech to vocoder features and back (FARGAN), from rade_c.
    impl_->speechEnc = rade_speech_enc_open();
    impl_->speechDec = rade_speech_dec_open();
    if (impl_->speechEnc == nullptr || impl_->speechDec == nullptr)
        throw std::runtime_error("cannot create the RADE speech encoder and decoder");

    // Naming follows the backend: fifo1 is the transmit path, fifo2 the receive path.
    impl_->fifos.infifo1 = new GenericFIFO<short>(fifoSamples(params.headsetSampleRate));
    impl_->fifos.outfifo1 = new GenericFIFO<short>(fifoSamples(params.radioSampleRate));
    impl_->fifos.infifo2 = new GenericFIFO<short>(fifoSamples(params.radioSampleRate));
    impl_->fifos.outfifo2 = new GenericFIFO<short>(fifoSamples(params.headsetSampleRate));

    auto rtHelper = std::make_shared<MinimalRealtimeHelper>();
    impl_->txThread = std::make_unique<MinimalTxRxThread>(
        true, params.headsetSampleRate, params.radioSampleRate, rtHelper, impl_->rade,
        impl_->speechEnc, impl_->speechDec, impl_->radeText, &impl_->fifos);
    impl_->rxThread = std::make_unique<MinimalTxRxThread>(
        false, params.radioSampleRate, params.headsetSampleRate, rtHelper, impl_->rade,
        impl_->speechEnc, impl_->speechDec, impl_->radeText, &impl_->fifos);
}

Modem::~Modem()
{
    stop();
    impl_->txThread.reset();
    impl_->rxThread.reset();
    delete impl_->fifos.infifo1;
    delete impl_->fifos.outfifo1;
    delete impl_->fifos.infifo2;
    delete impl_->fifos.outfifo2;
    rade_speech_enc_close(impl_->speechEnc);
    rade_speech_dec_close(impl_->speechDec);
    rade_text_destroy(impl_->radeText);
    rade_close(impl_->rade);
    rade_finalize();
}

void Modem::start()
{
    if (impl_->running) return;
    g_tx.store(false);
    endingTx.store(false);
    impl_->txThread->start();
    impl_->rxThread->start();
    impl_->txThread->waitForReady();
    impl_->rxThread->waitForReady();
    impl_->txThread->signalToStart();
    impl_->rxThread->signalToStart();
    impl_->running = true;
}

void Modem::stop()
{
    if (!impl_->running) return;
    impl_->txThread->stop();
    impl_->rxThread->stop();
    g_tx.store(false);
    endingTx.store(false);
    impl_->running = false;
}

void Modem::startTx()
{
    g_eoo_enqueued.store(false);
    endingTx.store(false);
    g_tx.store(true);
}

void Modem::endTx()
{
    endingTx.store(true);
}

bool Modem::txDrained() const
{
    return g_eoo_enqueued.load() && impl_->fifos.outfifo1->numUsed() == 0;
}

void Modem::finishTx()
{
    g_tx.store(false);
    endingTx.store(false);
}

bool Modem::writeMic(const short* samples, int count)
{
    // Mic audio only matters while transmitting. Once the over is ending, the
    // TX thread must see the FIFO run empty before it sends the end-of-over frame.
    if (!g_tx.load() || endingTx.load()) return false;
    return impl_->fifos.infifo1->write(const_cast<short*>(samples), count) == 0;
}

int Modem::radioOutAvailable() const
{
    return impl_->fifos.outfifo1->numUsed();
}

bool Modem::readRadioOut(short* samples, int count)
{
    return impl_->fifos.outfifo1->read(samples, count) == 0;
}

bool Modem::writeRadioIn(const short* samples, int count)
{
    if (g_tx.load()) return false;
    return impl_->fifos.infifo2->write(const_cast<short*>(samples), count) == 0;
}

int Modem::speakerAvailable() const
{
    return impl_->fifos.outfifo2->numUsed();
}

bool Modem::readSpeaker(short* samples, int count)
{
    return impl_->fifos.outfifo2->read(samples, count) == 0;
}

bool Modem::sync() const
{
    return impl_->rxThread->getSync() != 0;
}

int Modem::snrDb() const
{
    return impl_->rxThread->getSnr();
}

std::string Modem::lastRxCallsign() const
{
    return impl_->readCallsign().first;
}

unsigned Modem::rxCallsignCount() const
{
    return impl_->readCallsign().second;
}

} // namespace fdve
