// Windows frame decoder behind EditorMediaThumbnailDecoder: the counterpart
// of the AVAssetImageGenerator leased by EditorMediaThumbnailRequest
// (preferred track transform, maximum size, symmetric time tolerance).
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "editor/EditorThumbnails.h"
namespace dogsc {
EditorThumbnailDecoderFactory windowsThumbnailDecoderFactory();
} // namespace dogsc
