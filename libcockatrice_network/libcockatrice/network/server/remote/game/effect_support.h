#ifndef SERVER_EFFECT_SUPPORT_H
#define SERVER_EFFECT_SUPPORT_H

/**
 * What the resolver (server_card_effects.cpp) and effect handlers (effects/) share. This umbrella pulls in every
 * effect_support_*.h subsystem header; a file that needs only some of them includes those instead (#4657).
 */
#include "effect_support_board_eval.h"
#include "effect_support_card_snapshot.h"
#include "effect_support_counter_mill.h"
#include "effect_support_damage.h"
#include "effect_support_draw.h"
#include "effect_support_identity.h"
#include "effect_support_move_verdict.h"
#include "effect_support_offer_lifecycle.h"
#include "effect_support_repeat.h"
#include "effect_support_replacement_gates.h"
#include "effect_support_token_planner.h"
#include "effect_support_untap_face_up.h"
#include "effect_support_utils.h"

#endif
