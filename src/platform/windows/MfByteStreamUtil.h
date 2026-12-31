#pragma once
#include <QDir>
#include <QFileInfo>
#include <QString>
#include <string>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <winrt/base.h>

namespace dogsc {

inline std::wstring normalizeWindowsMfPath(const QString &path) {
    QString native = QDir::toNativeSeparators(QFileInfo(path).absoluteFilePath());
    if (native.size() >= 240 && !native.startsWith(QStringLiteral(R"(\\?\)"))) {
        if (native.startsWith(QStringLiteral(R"(\\)"))) {
            native = QStringLiteral(R"(\\?\UNC\)") + native.mid(2);
        } else {
            native = QStringLiteral(R"(\\?\)") + native;
        }
    }
    return native.toStdWString();
}

inline HRESULT openMfSourceReader(const QString &path, IMFAttributes *attrs,
                                  IMFSourceReader **outReader) {
    winrt::com_ptr<IMFByteStream> byteStream;
    const std::wstring normalized = normalizeWindowsMfPath(path);
    HRESULT hr = MFCreateFile(MF_ACCESSMODE_READ, MF_OPENMODE_FAIL_IF_NOT_EXIST,
                              MF_FILEFLAGS_NONE, normalized.c_str(), byteStream.put());
    if (FAILED(hr))
        return hr;
    if (auto streamAttrs = byteStream.try_as<IMFAttributes>()) {
        const QString suffix = QFileInfo(path).suffix();
        const std::wstring originName =
            suffix.isEmpty() ? std::wstring(L"media.mp4")
                             : (std::wstring(L"media.") + suffix.toStdWString());
        (void)streamAttrs->SetString(MF_BYTESTREAM_ORIGIN_NAME, originName.c_str());
    }
    return MFCreateSourceReaderFromByteStream(byteStream.get(), attrs, outReader);
}

inline HRESULT createMfSinkWriter(const QString &path, IMFAttributes *attrs,
                                  IMFSinkWriter **outWriter) {
    winrt::com_ptr<IMFByteStream> byteStream;
    const std::wstring normalized = normalizeWindowsMfPath(path);
    HRESULT hr = MFCreateFile(MF_ACCESSMODE_READWRITE, MF_OPENMODE_DELETE_IF_EXIST,
                              MF_FILEFLAGS_NONE, normalized.c_str(), byteStream.put());
    if (FAILED(hr))
        return hr;
    const QString suffix = QFileInfo(path).suffix();
    const std::wstring extUrl =
        suffix.isEmpty() ? std::wstring(L".mp4") : (std::wstring(L".") + suffix.toStdWString());
    return MFCreateSinkWriterFromURL(extUrl.c_str(), byteStream.get(), attrs, outWriter);
}

} // namespace dogsc
