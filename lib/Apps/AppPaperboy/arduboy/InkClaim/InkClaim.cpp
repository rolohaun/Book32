// Ink Claim, an original territory game written for InkDeck (MIT licensed).
// InkClaim.inc is an Arduboy sketch but for its includes.
#if defined(BOARD_LILYGO_T5S3_PRO) || defined(BOARD_SEEED_STICKY) || defined(BOARD_METALIO_EINK4_PLUS)
#include "../ArduboyCompat.h"

namespace inkclaim {
#include "InkClaim.inc"
}
#endif
