#pragma once

#include "app_messages.h"
#include "config_store.h"

namespace learning_intake {

void BeginObservation(HWND window, uint64_t sequence, const Config& config);
void EndObservation(HWND window);
void OnEdit(HWND window, bool submitting, const Config& config);
bool OnTimer(HWND window, UINT_PTR timer, const Config& config);
void HandleReflection(HWND window, const Config& config);

} // namespace learning_intake
