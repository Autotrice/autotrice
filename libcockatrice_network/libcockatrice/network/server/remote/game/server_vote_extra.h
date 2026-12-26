#ifndef COCKATRICE_SERVER_VOTE_EXTRA_H
#define COCKATRICE_SERVER_VOTE_EXTRA_H

// ADDITIONAL-VOTE: how many extra votes a player casts while voting (`Mode$ Continuous | Affected$ You |
// AdditionalVote$ N`, Brago's Representative). Read at the moment the voter votes: every face-up permanent the voter
// controls adds its N; the votes of several sources stack. Nothing is stored, so planning again reads the same count.

#include "server_card.h"
#include "server_cardzone.h"
#include "server_game.h"
#include "server_player.h"
#include "server_rules_support.h"

#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/vote_static.h>
#include <libcockatrice/utility/zone_names.h>

namespace serverrules
{

inline int extraVotesFor(Server_Game *game, const rules::CardScriptLibrary &library, const Server_Player *voter)
{
    if (!game || !voter) {
        return 0;
    }
    const Server_CardZone *table = voter->getZones().value(ZoneNames::TABLE);
    if (!table) {
        return 0;
    }
    int extra = 0;
    for (const Server_Card *card : table->getCards()) {
        if (card->getFaceDown() || card->isOfferedTrigger()) {
            continue;
        }
        const rules::CardFace *face = faceOf(library, card);
        if (!face) {
            continue;
        }
        for (const rules::ScriptAbility &ability : face->statics) {
            const rules::VoteStatic vote = rules::VoteStatic::parse(ability);
            if (vote.isSupported()) {
                extra += vote.extraVotes;
            }
        }
    }
    return extra;
}

} // namespace serverrules

#endif
