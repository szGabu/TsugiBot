// player_appearance.h - player model and colors for new bots.
//
// Mods whose liblist.gam sets "nomodels" "1" don't let players choose a model
// (or colors), so bots keep whatever the game gives them. Everywhere else a
// bot uses the Model / TopColor / BottomColor of its profile, and when the
// profile leaves one unset, a random installed player model and random
// colors (0-255).

#pragma once

class BotProfile;

// Re-read liblist.gam and rescan models/player. Called on every map change.
void PlayerAppearance_Reset();

// true unless the mod's liblist.gam sets "nomodels" "1"
bool PlayerAppearance_ModelsAllowed();

// a random player model installed for this mod, or "" if none was found
const char *PlayerAppearance_RandomModel();

// write "model", "topcolor" and "bottomcolor" into a new bot's userinfo
void PlayerAppearance_Apply(int index, char *infobuffer, const BotProfile *profile);
