#pragma once
#include <string>

// The mod's one entry in the texts the game writes into every save. Game thread, with a character loaded.
namespace twin::saveentry
{
struct Entry
{
    bool available = false; // the game's map was found and is what we expect
    bool present = false;
    bool ours = false; // still the object we put there. A loaded save always brings a new one.
    std::string text;
};
Entry read();
void accept();                       // the entry just read is now the one we know
bool write(const std::string &text); // goes along with the game's next save
} // namespace twin::saveentry
