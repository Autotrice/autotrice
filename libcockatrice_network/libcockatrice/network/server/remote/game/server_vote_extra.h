#ifndef COCKATRICE_SERVER_VOTE_EXTRA_H
#define COCKATRICE_SERVER_VOTE_EXTRA_H

// ADDITIONAL-VOTE: how many extra votes a player casts while voting (`Mode$ Continuous | Affected$ You |
// AdditionalVote$ N`, Brago's Representative). Read at the moment the voter votes: every face-up permanent (phased-out
// ones do not exist, CR 702.26b) the voter controls adds its N; the votes of several sources stack. Nothing is stored,
// so planning again reads the same count. `AdditionalOptionalVote$ N` (Ballot Broker, Tivit) adds votes the voter may
// decline: voteexpand::castCount asks one yes/no prompt per optional vote before the voter's first vote.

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

struct VoteExtras
{
    int mandatory = 0; ///< `AdditionalVote$`: votes the voter must cast
    int optional = 0;  ///< `AdditionalOptionalVote$`: votes the voter may cast, each offered with a yes/no prompt
};

inline VoteExtras voteExtrasFor(Server_Game *game, const rules::CardScriptLibrary &library, const Server_Player *voter)
{
    VoteExtras extras;
    if (!game || !voter) {
        return extras;
    }
    for (const Server_Card *card : permanentsOf(voter)) {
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
                extras.mandatory += vote.extraVotes;
                extras.optional += vote.optionalVotes;
            }
        }
    }
    return extras;
}

inline int extraVotesFor(Server_Game *game, const rules::CardScriptLibrary &library, const Server_Player *voter)
{
    return voteExtrasFor(game, library, voter).mandatory;
}

} // namespace serverrules

#endif
