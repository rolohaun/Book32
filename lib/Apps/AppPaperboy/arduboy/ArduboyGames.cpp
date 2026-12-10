#if defined(BOARD_LILYGO_T5S3_PRO) || defined(BOARD_SEEED_STICKY) || defined(BOARD_METALIO_EINK4_PLUS)
#include "ArduboyGames.h"

namespace ultrahop { void setup(); void loop(); }
namespace inkclaim { void setup(); void loop(); }

const ArduboyGame ARDUBOY_GAMES[ARDUBOY_GAME_COUNT] = {
    {"Ultra Hop", ultrahop::setup, ultrahop::loop},
    {"Ink Claim", inkclaim::setup, inkclaim::loop},
};
#endif
