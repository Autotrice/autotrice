// The links a handler leaves behind are built, not written as text and re-read (#4656). The Connive stage and
// SetState TurnFaceUp continuations are pinned by connive_n_test, t8_850_connive_multi_subject_test and
// t8_773_setstate_reveal_and_faces_test.
#include "game/effect_handler.h"

#include <gtest/gtest.h>

class RNG_Abstract;
// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

TEST(ContinuationTyped, CharmMemoryLinkReadsAsItsScriptLine)
{
    const rules::ScriptAbility charm =
        rules::ScriptAbility::parse(QStringLiteral("SP$ Charm | Choices$ DBA,DBB | ChoiceRestriction$ ThisTurn "));
    const rules::ScriptAbility link = effecthandlers::charmMemoryLink(charm, {QStringLiteral("DBA")});
    EXPECT_TRUE(link == rules::ScriptAbility::parse(
                            QStringLiteral("DB$ CharmMemory | Ability$ DBA,DBB | Restriction$ ThisTurn | Modes$ DBA")));
}
