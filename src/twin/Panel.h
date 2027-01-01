#pragma once
#include "twin/Slots.h"
#include "twin/Touch.h"
namespace twin
{
bool show(const Slots &, const Gesture &gesture, bool assigning, const std::string &feedback, bool refresh);
void hide();
bool owned(Slot slot);
} // namespace twin
