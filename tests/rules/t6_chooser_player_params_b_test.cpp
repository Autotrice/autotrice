// T6-CHOOSER-PLAYER-PARAMS-B: EffectOwner reads the player forms the server resolves. The first pass accepted
// only the controller word and the target forms; the server (EffectStaticHandler) resolves the owner with
// definedresolver::resolvePlayers, so the trigger-named, source-owner and remembered-card forms are read too.
// A remembered form still needs a producer earlier in the chain. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/copy_spec.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
const QMap<QString, QString> kSvars{
    {"Cheaper", "Mode$ ReduceCost | ValidCard$ Card | Type$ Spell | Activator$ You | Amount$ 1"},
};

EffectStaticSpec parse(const QString &link)
{
    return EffectStaticSpec::parse(ScriptAbility::parse(link), kSvars);
}

bool ownerRefused(const QString &link)
{
    return parse(link).reasons.contains(QStringLiteral("param:Effect.EffectOwner"));
}

QStringList chainReasons(const QString &text)
{
    const FaceSupport s =
        checkSupport(CardScript::parse(QStringLiteral("Name:Test Card\nManaCost:2\nTypes:Sorcery\n") + text).faces[0]);
    return s.abilities.isEmpty() ? QStringList{QStringLiteral("no ability")} : s.abilities[0].reasons;
}

// An earlier ChangeZone remembers the card the Effect link is owned by.
const char *kRememberProducer =
    "A:SP$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Exile | RememberChanged$ True | "
    "SubAbility$ DBA\nSVar:DBA:DB$ Effect | StaticAbilities$ Cheaper | EffectOwner$ RememberedOwner\n";
const char *kNoProducer =
    "A:SP$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Exile | SubAbility$ DBA\n"
    "SVar:DBA:DB$ Effect | StaticAbilities$ Cheaper | EffectOwner$ RememberedOwner\n";
} // namespace

TEST(T6ChooserPlayerParamsB, EffectOwnerReadsTriggerNamedAndSourcePlayers)
{
    // Curse of Hospitality / Gonti: the effect belongs to the controller of the damage source.
    EXPECT_FALSE(ownerRefused("DB$ Effect | StaticAbilities$ Cheaper | EffectOwner$ TriggeredSourceController"));
    // Personal Incarnation: the source card's owner is always known.
    EXPECT_FALSE(ownerRefused("DB$ Effect | StaticAbilities$ Cheaper | EffectOwner$ CardOwner"));
}

TEST(T6ChooserPlayerParamsB, EffectOwnerReadsTargetedWithoutADuration)
{
    // Moonhold has no Duration$: the effect lasts to end of turn. Duration is judged by the Effect family.
    const EffectStaticSpec spec =
        parse("SP$ Effect | ValidTgts$ Player | EffectOwner$ Targeted | StaticAbilities$ Cheaper");
    EXPECT_FALSE(spec.reasons.contains(QStringLiteral("param:Effect.EffectOwner")));
    EXPECT_TRUE(spec.ownedByTarget);
    // A card target is not a player: the owner stays refused.
    EXPECT_TRUE(ownerRefused("SP$ Effect | ValidTgts$ Creature | EffectOwner$ Targeted | StaticAbilities$ Cheaper"));
}

TEST(T6ChooserPlayerParamsB, EffectOwnerReadsTargetedWithRememberObjects)
{
    // Vulcan Mind-Meld: the targeted opponent owns the effect that may play the remembered cards.
    const EffectStaticSpec spec = parse("SP$ Effect | ValidTgts$ Opponent | EffectOwner$ Targeted | "
                                        "RememberObjects$ Remembered | Duration$ Permanent | StaticAbilities$ Cheaper");
    EXPECT_FALSE(spec.reasons.contains(QStringLiteral("param:Effect.EffectOwner")));
}

TEST(T6ChooserPlayerParamsB, EffectOwnerRememberedNeedsAProducer)
{
    EXPECT_FALSE(
        chainReasons(QString::fromLatin1(kRememberProducer)).contains(QStringLiteral("param:Effect.EffectOwner")));
    EXPECT_TRUE(chainReasons(QString::fromLatin1(kNoProducer)).contains(QStringLiteral("param:Effect.EffectOwner")));
    // `RememberedOwner.Opponent` is read since #4107: the opponents among the players an earlier link remembered. A
    // chain that remembers cards, or nobody, stays manual.
    EXPECT_FALSE(ownerRefused("DB$ Effect | StaticAbilities$ Cheaper | EffectOwner$ RememberedOwner.Opponent"));
    for (const char *chain : {kRememberProducer, kNoProducer}) {
        const QString opponents = QString::fromLatin1(chain).replace(
            QStringLiteral("EffectOwner$ RememberedOwner"), QStringLiteral("EffectOwner$ RememberedOwner.Opponent"));
        EXPECT_TRUE(chainReasons(opponents).contains(QStringLiteral("param:Effect.EffectOwner")))
            << opponents.toStdString();
    }
}

TEST(T6ChooserPlayerParamsB, CopyPermanentReadsTheRememberedCardsController)
{
    const QMap<QString, QString> none;
    const auto parsed = [&none](const char *line) {
        CopySpec spec;
        EXPECT_TRUE(CopySpec::parse(ScriptAbility::parse(QString::fromLatin1(line)), none, spec)) << line;
        return spec;
    };
    // Dedicated Dollmaker / Parallel Evolution: the remembered card's controller creates the token.
    EXPECT_TRUE(parsed("DB$ CopyPermanent | Defined$ Remembered | Controller$ RememberedController").isSupported());
    EXPECT_TRUE(parsed("DB$ CopyPermanent | Defined$ Remembered | Controller$ RememberedOwner").isSupported());
    // `Remembered` here would be the players a discard remembered, not a card's controller.
    EXPECT_FALSE(parsed("DB$ CopyPermanent | Defined$ Remembered | Controller$ Remembered").isSupported());
    // Arcane Artisan: an earlier link targeted the player, then the imprinted card is copied for them. (The
    // imprinted subject itself is a separate reason.)
    EXPECT_FALSE(parsed("DB$ CopyPermanent | Defined$ Imprinted | Controller$ Targeted")
                     .unsupported.contains("param:CopyPermanent.Controller"));
    // Without anything to name, the targeted form stays manual.
    EXPECT_TRUE(parsed("DB$ CopyPermanent | Defined$ Targeted | Controller$ TargetedPlayer")
                    .unsupported.contains("param:CopyPermanent.Controller"));
}

TEST(T6ChooserPlayerParamsB, CopyPermanentReadsTheIterationCardsController)
{
    // Parallel Evolution: RepeatEach over the creature tokens, each controller copies its own token.
    const QStringList reasons = chainReasons(
        QStringLiteral("A:SP$ RepeatEach | RepeatCards$ Creature.token | RepeatSubAbility$ DBClone\n"
                       "SVar:DBClone:DB$ CopyPermanent | Defined$ Remembered | Controller$ RememberedController\n"));
    EXPECT_FALSE(reasons.contains(QStringLiteral("param:CopyPermanent.Controller")))
        << reasons.join(QLatin1Char(',')).toStdString();
}

TEST(T6ChooserPlayerParamsB, EffectOwnerKeepsUnreadableFormsManual)
{
    for (const char *link :
         {"DB$ Effect | StaticAbilities$ Cheaper | EffectOwner$ Nonsense",
          "DB$ Effect | StaticAbilities$ Cheaper | RememberObjects$ Remembered | EffectOwner$ Player.Opponent"}) {
        EXPECT_TRUE(ownerRefused(QString::fromLatin1(link))) << link;
    }
    // The owner of the imprinted cards is read since #4107, in a chain that imprints some.
    EXPECT_FALSE(ownerRefused(QStringLiteral("DB$ Effect | StaticAbilities$ Cheaper | EffectOwner$ ImprintedOwner")));
    EXPECT_TRUE(chainReasons(QStringLiteral("A:SP$ Effect | StaticAbilities$ Cheaper | EffectOwner$ ImprintedOwner\n"
                                            "SVar:Cheaper:Mode$ ReduceCost | ValidCard$ Card | Type$ Spell | "
                                            "Activator$ You | Amount$ 1\n"))
                    .contains(QStringLiteral("param:Effect.EffectOwner")));
    // The player an earlier link targeted (Moonhold) or remembered (Chandra, Roaring Flame) is read ...
    EXPECT_FALSE(ownerRefused(QStringLiteral("DB$ Effect | StaticAbilities$ Cheaper | EffectOwner$ TargetedPlayer")));
    EXPECT_FALSE(
        ownerRefused(QStringLiteral("DB$ Effect | StaticAbilities$ Cheaper | EffectOwner$ Player.IsRemembered")));
    // ... and a chain that remembers nobody stays manual.
    EXPECT_TRUE(chainReasons(QStringLiteral("A:SP$ Effect | StaticAbilities$ Cheaper | EffectOwner$ "
                                            "Player.IsRemembered\nSVar:Cheaper:Mode$ ReduceCost | ValidCard$ Card | "
                                            "Type$ Spell | Activator$ You | Amount$ 1\n"))
                    .contains(QStringLiteral("param:Effect.EffectOwner")));
}
