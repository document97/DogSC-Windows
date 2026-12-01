// ProjectValidator.swift and ProjectTimelineEditingTransforms.swift validation.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "RecorderProject.h"
namespace dogsc {
// Validation never repairs authored values. Editing and persistence share this boundary.
void validateTimeline(const ProjectTimeline &timeline,
                      std::optional<double> fullSourceDuration = std::nullopt);
void validateProject(const RecorderProject &project);
} // namespace dogsc
