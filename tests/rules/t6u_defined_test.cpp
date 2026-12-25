// T6U-DEFINED: the generic Defined$ forms that had no Plan 5 group. Forge's generic event-object
// spellings (TriggeredObject, TriggeredLastStateBattlefield) read the same trigger record as
// TriggeredCard, and DefendingPlayer is the short spelling of TriggeredDefendingPlayer the server's
// chooser already normalizes. Forms that need state the server does not keep stay refused with the
// form named, so the ability stays manual instead of guessing.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/copy_spec.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/player_spec.h>

using namespace rules;

namespace
{
QString joined(const QStringList &reasons)
{
    return reasons.join(QStringLiteral(", "));
}
} // namespace

TEST(DefinedSpecT6u, GenericEventObjectSpellingsReadTheTriggeredRecord)
{
    for (const char *form : {"TriggeredObject", "TriggeredObjectLKICopy", "TriggeredObjects"}) {
        const DefinedSpec spec = DefinedSpec::parse(QString::fromLatin1(form));
        EXPECT_EQ(spec.kind, DefinedSpec::Triggered) << form;
        EXPECT_TRUE(spec.usesTriggered()) << form;
        // The trigger record is enough: no selector and no API-specific refusal.
        EXPECT_TRUE(spec.isSupported()) << form;
        EXPECT_TRUE(spec.reasons(QStringLiteral("Destroy"), false).isEmpty()) << form;
    }
    EXPECT_FALSE(DefinedSpec::parse(QStringLiteral("TriggeredObject")).lkiCopy);
    EXPECT_TRUE(DefinedSpec::parse(QStringLiteral("TriggeredObjectLKICopy")).lkiCopy);
    EXPECT_TRUE(DefinedSpec::parse(QStringLiteral("TriggeredObjects")).plural);
}

TEST(DefinedSpecT6u, LastStateBattlefieldIsTheTriggeredCardAsItLastWas)
{
    // Forge's TriggeredLastStateBattlefield[LKICopy]: the event object's last battlefield state, which is the
    // record's LKI. A copy of it is a subject the copy family reads (CopySpec::isSubjectForm).
    const DefinedSpec plain = DefinedSpec::parse(QStringLiteral("TriggeredLastStateBattlefield"));
    EXPECT_EQ(plain.kind, DefinedSpec::Triggered);
    EXPECT_FALSE(plain.lkiCopy);
    const DefinedSpec lki = DefinedSpec::parse(QStringLiteral("TriggeredLastStateBattlefieldLKICopy"));
    EXPECT_EQ(lki.kind, DefinedSpec::Triggered);
    EXPECT_TRUE(lki.lkiCopy);
    EXPECT_TRUE(CopySpec::isSubjectForm(QStringLiteral("TriggeredLastStateBattlefieldLKICopy")));
    // A filter on it is judged like any other Triggered* selector: a readable one keeps the form supported.
    const DefinedSpec filtered =
        DefinedSpec::parse(QStringLiteral("TriggeredLastStateBattlefieldLKICopy.Creature"));
    EXPECT_EQ(filtered.kind, DefinedSpec::Triggered);
    EXPECT_TRUE(filtered.selectorErrors.isEmpty()) << joined(filtered.selectorErrors).toStdString();
}

TEST(DefinedSpecT6u, FormsNeedingUnkeptServerStateStayManual)
{
    // The controller of an imprinted card is not a form the shared Defined reader resolves.
    EXPECT_EQ(DefinedSpec::parse(QStringLiteral("ImprintedController")).kind, DefinedSpec::Unsupported);
    EXPECT_EQ(DefinedSpec::parse(QStringLiteral("SourceFirstSpell")).kind, DefinedSpec::Unsupported);
    // Spawner> reads the event of the trigger that made this one; the cards its cost sacrificed are not kept.
    EXPECT_EQ(DefinedSpec::parse(QStringLiteral("Spawner>Sacrificed")).kind, DefinedSpec::Unsupported);
    // The reason names the form, so the ability stays manual.
    EXPECT_EQ(joined(DefinedSpec::parse(QStringLiteral("ImprintedController"))
                         .reasons(QStringLiteral("AddTurn"), false))
                  .toStdString(),
              "defined:AddTurn.ImprintedController");
}

TEST(PlayerSpecT6u, DefendingPlayerIsTheTriggeredDefender)
{
    // Forge writes both; the server's chooser normalizes DefendingPlayer to TriggeredDefendingPlayer.
    const PlayerSpec shortForm = PlayerSpec::parse(QStringLiteral("DefendingPlayer"));
    EXPECT_EQ(shortForm.kind, PlayerSpec::Kind::TriggeredDefendingPlayer);
    EXPECT_TRUE(shortForm.usesTriggered());
    EXPECT_EQ(shortForm.kind, PlayerSpec::parse(QStringLiteral("TriggeredDefendingPlayer")).kind);
}

TEST(PlayerSpecT6u, NotedPlayersAreReadByName)
{
    // Noted-for-* players are Forge's Bookkeeping notes, which the server keeps by name (#3261).
    for (const char *name : {"ExileDraw", "Discard", "Stargate"}) {
        const PlayerSpec spec = PlayerSpec::parse(QStringLiteral("Player.NotedFor") + QString::fromLatin1(name));
        EXPECT_EQ(spec.kind, PlayerSpec::Kind::NotedFor) << name;
        EXPECT_EQ(spec.notedName, QString::fromLatin1(name));
        EXPECT_EQ(spec.base, PlayerSpec::Kind::Each) << name;
    }
    EXPECT_EQ(PlayerSpec::parse(QStringLiteral("Opponent.NotedForDiscard")).base, PlayerSpec::Kind::Opponents);
    // Without a name the parser refuses rather than widening to every player.
    EXPECT_EQ(PlayerSpec::parse(QStringLiteral("Player.NotedFor")).kind, PlayerSpec::Kind::Unsupported);
}
