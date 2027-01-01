#pragma once
#include "twin/Slots.h"
namespace twin
{
bool show(const Slots &, int side, int selected, bool assigning, const std::string &feedback, bool refresh);
void hide();
bool owned(Slot slot);
} // namespace twin
