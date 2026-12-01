// Windows native SAPI 5 dictation voice-following engine implementation.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#include "StudioPrompterSpeech.h"
#include <QMetaObject>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <sapi.h>
#include <wrl/client.h>
#endif

namespace dogsc {

StudioPrompterSpeechEngine::StudioPrompterSpeechEngine(QObject *parent) : QObject(parent) {
#ifdef Q_OS_WIN
    m_stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
#endif
}

StudioPrompterSpeechEngine::~StudioPrompterSpeechEngine() {
    stop();
#ifdef Q_OS_WIN
    if (m_stopEvent) {
        CloseHandle(static_cast<HANDLE>(m_stopEvent));
        m_stopEvent = nullptr;
    }
#endif
}

void StudioPrompterSpeechEngine::start() {
    if (m_running.exchange(true))
        return;
    m_stopRequested.store(false);
#ifdef Q_OS_WIN
    if (m_stopEvent)
        ResetEvent(static_cast<HANDLE>(m_stopEvent));
#endif
    m_thread = std::thread([this]() { runWorker(); });
}

void StudioPrompterSpeechEngine::stop() {
    m_stopRequested.store(true);
#ifdef Q_OS_WIN
    if (m_stopEvent)
        SetEvent(static_cast<HANDLE>(m_stopEvent));
#endif
    if (m_thread.joinable())
        m_thread.join();
    m_running.store(false);
}

void StudioPrompterSpeechEngine::runWorker() {
#ifndef Q_OS_WIN
    QMetaObject::invokeMethod(
        this, [this]() { emit unavailable(QStringLiteral("当前平台不支持原生语音跟随")); },
        Qt::QueuedConnection);
    m_running.store(false);
    return;
#else
    using Microsoft::WRL::ComPtr;
    const HRESULT coHr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const bool didInitCom = SUCCEEDED(coHr);

    auto failWith = [this, didInitCom](const QString &msg) {
        if (didInitCom)
            CoUninitialize();
        m_running.store(false);
        QMetaObject::invokeMethod(
            this, [this, msg]() { emit unavailable(msg); }, Qt::QueuedConnection);
    };

    ComPtr<ISpRecognizer> recognizer;
    if (FAILED(CoCreateInstance(CLSID_SpInprocRecognizer, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&recognizer)))) {
        failWith(QStringLiteral("系统未检测到 Windows 语音识别引擎，已自动保持匀速滚动"));
        return;
    }

    // Bind default microphone audio input token via ISpObjectTokenCategory (no ATL sphelper needed).
    ComPtr<ISpObjectTokenCategory> audioCategory;
    if (SUCCEEDED(CoCreateInstance(CLSID_SpObjectTokenCategory, nullptr, CLSCTX_INPROC_SERVER,
                                   IID_PPV_ARGS(&audioCategory)))) {
        if (SUCCEEDED(audioCategory->SetId(SPCAT_AUDIOIN, FALSE))) {
            LPWSTR defaultId = nullptr;
            if (SUCCEEDED(audioCategory->GetDefaultTokenId(&defaultId)) && defaultId) {
                ComPtr<ISpObjectToken> audioToken;
                if (SUCCEEDED(CoCreateInstance(CLSID_SpObjectToken, nullptr, CLSCTX_INPROC_SERVER,
                                               IID_PPV_ARGS(&audioToken))) &&
                    SUCCEEDED(audioToken->SetId(nullptr, defaultId, FALSE))) {
                    recognizer->SetInput(audioToken.Get(), TRUE);
                }
                CoTaskMemFree(defaultId);
            }
        }
    }

    ComPtr<ISpRecoContext> context;
    if (FAILED(recognizer->CreateRecoContext(&context)) || !context) {
        failWith(QStringLiteral("无法初始化语音识别上下文"));
        return;
    }

    const ULONGLONG interest = SPFEI(SPEI_HYPOTHESIS) | SPFEI(SPEI_RECOGNITION);
    context->SetInterest(interest, interest);
    context->SetNotifyWin32Event();
    const HANDLE recoEvent = context->GetNotifyEventHandle();

    ComPtr<ISpRecoGrammar> grammar;
    if (FAILED(context->CreateGrammar(1, &grammar)) || !grammar ||
        FAILED(grammar->LoadDictation(nullptr, SPLO_STATIC)) ||
        FAILED(grammar->SetDictationState(SPRS_ACTIVE))) {
        failWith(QStringLiteral("系统未启用中文/英文语音听写语言包，已自动使用匀速滚动"));
        return;
    }

    if (FAILED(recognizer->SetRecoState(SPRST_ACTIVE))) {
        failWith(QStringLiteral("麦克风语音识别启动失败，请检查系统语音与麦克风权限"));
        return;
    }

    QMetaObject::invokeMethod(this, [this]() { emit listeningStarted(); }, Qt::QueuedConnection);

    HANDLE handles[2] = {static_cast<HANDLE>(m_stopEvent), recoEvent};
    while (!m_stopRequested.load()) {
        const DWORD wait = WaitForMultipleObjects(2, handles, FALSE, 250);
        if (wait == WAIT_OBJECT_0 || m_stopRequested.load())
            break;
        if (wait == WAIT_OBJECT_0 + 1) {
            SPEVENT ev{};
            ULONG fetched = 0;
            while (context->GetEvents(1, &ev, &fetched) == S_OK && fetched == 1) {
                if ((ev.eEventId == SPEI_HYPOTHESIS || ev.eEventId == SPEI_RECOGNITION) &&
                    ev.elParamType == SPET_LPARAM_IS_OBJECT && ev.lParam != 0) {
                    auto *result = reinterpret_cast<ISpRecoResult *>(ev.lParam);
                    LPWSTR rawText = nullptr;
                    if (SUCCEEDED(result->GetText(SP_GETWHOLEPHRASE, SP_GETWHOLEPHRASE, TRUE,
                                                  &rawText, nullptr)) &&
                        rawText) {
                        const QString qtext = QString::fromWCharArray(rawText);
                        CoTaskMemFree(rawText);
                        const bool isFinal = (ev.eEventId == SPEI_RECOGNITION);
                        if (!qtext.trimmed().isEmpty()) {
                            QMetaObject::invokeMethod(
                                this,
                                [this, qtext, isFinal]() {
                                    emit hypothesisRecognized(qtext, isFinal);
                                },
                                Qt::QueuedConnection);
                        }
                    }
                    result->Release();
                } else if (ev.elParamType == SPET_LPARAM_IS_OBJECT && ev.lParam != 0) {
                    reinterpret_cast<IUnknown *>(ev.lParam)->Release();
                } else if (ev.elParamType == SPET_LPARAM_IS_STRING && ev.lParam != 0) {
                    CoTaskMemFree(reinterpret_cast<void *>(ev.lParam));
                }
            }
        }
    }

    grammar->SetDictationState(SPRS_INACTIVE);
    recognizer->SetRecoState(SPRST_INACTIVE);
    grammar.Reset();
    context.Reset();
    recognizer.Reset();
    if (didInitCom)
        CoUninitialize();
    m_running.store(false);
#endif
}

} // namespace dogsc
