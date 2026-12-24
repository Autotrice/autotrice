/** @file effect_static_multi_test.cpp
 *  @brief `DB$ Effect` with several statics, `Duration$ UntilEndOfCombat`, and links without statics. Made-up lines.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/cast_restriction.h>
#include <libcockatrice/rules/effects/effect_static.h>

using namespace rules;

namespace
{
const QMap<QString, QString> kSvars{
    {"Force", "Mode$ MustAttack | ValidCreature$ Card.IsRemembered"},
    {"Keep", "Mode$ CantAttack | ValidCard$ Creature.IsRemembered | Target$ You,Planeswalker.YouCtrl"},
    {"Cheaper", "Mode$ ReduceCost | ValidCard$ Card | Type$ Spell | Activator$ You | Amount$ 1"},
    {"Odd", "Mode$ NoSuchMode"},
    {"ByChosen", "Mode$ ReduceCost | ValidCard$ Card | Type$ Spell | Activator$ You | Amount$ Count$ChosenNumber"},
    {"X", "Count$xPaid"},
    {"BigAttack", "Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ Count$ChosenNumber"},
    {"Cast", "Mode$ Continuous | Affected$ Card.IsRemembered | MayPlay$ True | AffectedZone$ Exile"},
    {"Redirect", "Event$ Moved | ValidCard$ Card | Destination$ Graveyard | ReplaceWith$ Missing"},
};

EffectStaticSpec parse(const QString &link)
{
    return EffectStaticSpec::parse(ScriptAbility::parse(link), kSvars);
}
} // namespace

TEST(EffectStaticMultiTest, SeveralSupportedStaticsAreSupported)
{
    const EffectStaticSpec spec =
        parse("DB$ Effect | RememberObjects$ Remembered | StaticAbilities$ Force,Keep | Duration$ UntilEndOfCombat");
    EXPECT_EQ(spec.reasons, QStringList{});
    EXPECT_EQ(spec.statics, (QStringList{"Force", "Keep"}));
    EXPECT_TRUE(spec.untilEndOfCombat);
}

TEST(EffectStaticMultiTest, OneUnsupportedStaticKeepsTheLinkManualWithItsOwnReason)
{
    const EffectStaticSpec spec = parse("DB$ Effect | RememberObjects$ Remembered | StaticAbilities$ Force,Odd");
    EXPECT_EQ(spec.reasons, QStringList{"static:mode.NoSuchMode"});
}

TEST(EffectStaticMultiTest, PlayPermissionCannotEndWithCombat)
{
    EXPECT_TRUE(parse("DB$ Effect | RememberObjects$ Remembered | StaticAbilities$ Cast | Duration$ UntilEndOfCombat")
                    .reasons.contains("duration:UntilEndOfCombat"));
}

TEST(EffectStaticMultiTest, RejectedReplacementOnlyLinkIsNotAStaticCount)
{
    const EffectStaticSpec spec = parse("DB$ Effect | ReplacementEffects$ Redirect");
    EXPECT_FALSE(spec.supported());
    EXPECT_FALSE(spec.reasons.isEmpty());
    EXPECT_FALSE(spec.reasons.contains("static:count"));
}

TEST(EffectStaticMultiTest, LinkWithNothingToHoldIsStillAStaticCount)
{
    EXPECT_EQ(parse("DB$ Effect | Duration$ Permanent").reasons, QStringList{"static:count"});
}

TEST(EffectStaticMultiTest, ForgetOnCastSelectorsParseAndKeepTheSelector)
{
    for (const char *selector : {"Card.YouCtrl", "Card.nonCreature+YouCtrl", "Instant.YouCtrl,Sorcery.YouCtrl",
                                 "Card.ChosenType+YouCtrl", "Creature.YouCtrl"}) {
        const EffectStaticSpec spec =
            parse(QString("DB$ Effect | StaticAbilities$ Cheaper | ForgetOnCast$ %1").arg(selector));
        EXPECT_EQ(spec.reasons, QStringList{}) << selector;
        EXPECT_EQ(spec.forgetOnCast, QString(selector));
    }
}

TEST(EffectStaticMultiTest, SetChosenNumberFeedsACostReduction)
{
    const EffectStaticSpec spec =
        parse("DB$ Effect | SetChosenNumber$ X | StaticAbilities$ ByChosen | Duration$ Permanent");
    EXPECT_EQ(spec.reasons, QStringList{});
    EXPECT_EQ(spec.chosenNumber, QString("X"));
    EXPECT_EQ(parse("DB$ Effect | SetChosenNumber$ 3 | StaticAbilities$ ByChosen").reasons, QStringList{});
}

TEST(EffectStaticMultiTest, SetChosenNumberWithoutACostReaderStaysManual)
{
    EXPECT_TRUE(parse("DB$ Effect | SetChosenNumber$ 3 | StaticAbilities$ Cheaper")
                    .reasons.contains("param:Effect.SetChosenNumber.reader"));
    EXPECT_TRUE(parse("DB$ Effect | SetChosenNumber$ 3 | StaticAbilities$ BigAttack")
                    .reasons.contains("param:Effect.SetChosenNumber.reader"));
    EXPECT_TRUE(parse("DB$ Effect | SetChosenNumber$ 3 | StaticAbilities$ ByChosen | Triggers$ Odd")
                    .reasons.contains("param:Effect.SetChosenNumber.reader"));
}

TEST(EffectStaticMultiTest, SetChosenNumberNeedsAComputableAmount)
{
    EXPECT_TRUE(parse("DB$ Effect | SetChosenNumber$ | StaticAbilities$ ByChosen")
                    .reasons.contains("param:Effect.SetChosenNumber.amount"));
}

TEST(EffectStaticMultiTest, BoonIsAOneShotTrigger)
{
    const QMap<QString, QString> svars = {
        {"Up", "Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Command | Execute$ Heal"},
        {"Heal", "DB$ GainLife | Defined$ You | LifeAmount$ 2"},
        {"Other", "Mode$ Phase | Phase$ End of Turn | ValidPlayer$ You | TriggerZones$ Command | Execute$ Heal"},
        {"Pump", "Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1"},
    };
    const auto parseBoon = [&](const char *text) { return EffectStaticSpec::parse(ScriptAbility::parse(text), svars); };
    const EffectStaticSpec boon = parseBoon("DB$ Effect | Boon$ True | Duration$ Permanent | Triggers$ Up");
    EXPECT_EQ(boon.reasons, QStringList{});
    EXPECT_TRUE(boon.boon);
    EXPECT_TRUE(boon.permanent);
    EXPECT_FALSE(parseBoon("DB$ Effect | Boon$ False | Triggers$ Up").boon);
    EXPECT_FALSE(parseBoon("DB$ Effect | Triggers$ Up").boon);
    // A boon is one trigger that fires once: none or several has no single moment to remove it.
    EXPECT_TRUE(parseBoon("DB$ Effect | Boon$ True | StaticAbilities$ Pump").reasons.contains("param:Effect.Boon"));
    EXPECT_TRUE(parseBoon("DB$ Effect | Boon$ True | Triggers$ Up,Other").reasons.contains("param:Effect.Boon"));
    EXPECT_TRUE(parseBoon("DB$ Effect | Boon$ Sometimes | Triggers$ Up").reasons.contains("param:Effect.Boon"));
}

TEST(EffectStaticMultiTest, BoonSpellCastChainIsSupported)
{
    // The shape of a boon: a permanent Effect whose one trigger chains a second Effect that remembers the cast
    // spell and watches it leave the stack.
    const QMap<QString, QString> svars{
        {"SpellCast", "Mode$ SpellCast | ValidCard$ Creature | ValidActivatingPlayer$ You | TriggerZones$ Command | "
                      "Execute$ Repl"},
        {"Repl", "DB$ Effect | ReplacementEffects$ ETB | RememberObjects$ TriggeredCard | ExileOnMoved$ Stack"},
        {"ETB", "Event$ Moved | Origin$ Stack | Destination$ Battlefield | ValidCard$ Card.IsRemembered | "
                "ReplaceWith$ Add | ReplacementResult$ Updated"},
        {"Add", "DB$ PutCounter | ETB$ True | Defined$ ReplacedCard | CounterType$ P1P1 | CounterNum$ 1 | SubAbility$ "
                "RemoveSelf"},
        {"RemoveSelf", "DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile"},
    };
    const auto parse = [&](const char *text) { return EffectStaticSpec::parse(ScriptAbility::parse(text), svars); };
    const EffectStaticSpec boon = parse("DB$ Effect | Boon$ True | Duration$ Permanent | Triggers$ SpellCast");
    EXPECT_EQ(boon.reasons, QStringList{});
    EXPECT_TRUE(boon.boon);
    const EffectStaticSpec watched = parse("DB$ Effect | ReplacementEffects$ ETB | RememberObjects$ TriggeredCard | "
                                           "ExileOnMoved$ Stack");
    EXPECT_EQ(watched.reasons, QStringList{});
    EXPECT_EQ(watched.exileOnMoved, QString("Stack"));
}

TEST(EffectStaticMultiTest, ExileOnMovedWatchesTheStackForRememberedSpells)
{
    const QMap<QString, QString> svars = {
        {"Big", "Mode$ Continuous | Affected$ Card.IsRemembered | AddPower$ 2 | AddToughness$ 2"}};
    const auto parseMoved = [&](const char *text) {
        return EffectStaticSpec::parse(ScriptAbility::parse(text), svars);
    };
    const EffectStaticSpec stack =
        parseMoved("DB$ Effect | RememberObjects$ Self | ExileOnMoved$ Stack | StaticAbilities$ Big");
    EXPECT_EQ(stack.reasons, QStringList{});
    EXPECT_EQ(stack.exileOnMoved, QString("Stack"));
    // ForgetOnMoved still knows only the card zones the server prunes in place.
    EXPECT_FALSE(parseMoved("DB$ Effect | RememberObjects$ Self | ForgetOnMoved$ Stack | StaticAbilities$ Big")
                     .reasons.contains("param:Effect.ForgetOnMoved.Stack"));
    // An unknown zone is still refused.
    EXPECT_TRUE(parseMoved("DB$ Effect | RememberObjects$ Self | ExileOnMoved$ Hand | StaticAbilities$ Big")
                    .reasons.contains("param:Effect.ExileOnMoved.Hand"));
}

TEST(EffectStaticMultiTest, ExileOnMovedWithNothingRememberedWatchesTheCardItsLinesRead)
{
    const QMap<QString, QString> svars = {
        {"Plain", "Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1"},
        {"Limited", "Mode$ MinMaxBlocker | ValidCard$ Card.EffectSource | Max$ 1"},
        {"Play", "Mode$ Continuous | Affected$ Card.ChosenCard | AffectedZone$ Exile | MayPlay$ True"},
    };
    const auto parseMoved = [&](const char *text) {
        return EffectStaticSpec::parse(ScriptAbility::parse(text), svars);
    };
    // The card the static names as EffectSource (here a spell on the stack).
    const EffectStaticSpec source = parseMoved("DB$ Effect | ExileOnMoved$ Stack | StaticAbilities$ Limited");
    EXPECT_EQ(source.reasons, QStringList{});
    EXPECT_TRUE(source.watchesEffectSource);
    // The card the source keeps as ChosenCard, watched like a remembered one.
    const EffectStaticSpec chosen = parseMoved("DB$ Effect | ExileOnMoved$ Exile | StaticAbilities$ Play");
    EXPECT_EQ(chosen.reasons, QStringList{});
    EXPECT_EQ(chosen.rememberObjects, QString("ChosenCard"));
    // A line that names neither has no object to watch: still refused.
    EXPECT_TRUE(parseMoved("DB$ Effect | ExileOnMoved$ Battlefield | StaticAbilities$ Plain")
                    .reasons.contains("param:Effect.ExileOnMoved.nothing-remembered"));
}

TEST(EffectStaticMultiTest, ForgetOnCastFalseIsOrdinary)
{
    const EffectStaticSpec spec = parse("DB$ Effect | StaticAbilities$ Cheaper | ForgetOnCast$ False");
    EXPECT_EQ(spec.reasons, QStringList{});
    EXPECT_TRUE(spec.forgetOnCast.isEmpty());
}

TEST(EffectStaticMultiTest, ForgetOnCastRememberedSelectorStaysManual)
{
    EXPECT_TRUE(parse("DB$ Effect | StaticAbilities$ Cheaper | ForgetOnCast$ Card.IsRemembered")
                    .reasons.contains("param:Effect.ForgetOnCast.IsRemembered"));
}

TEST(EffectStaticMultiTest, ForgetOnCastWithATargetOrDurationStaysManual)
{
    EXPECT_FALSE(parse("DB$ Effect | StaticAbilities$ Cheaper | ForgetOnCast$ Card.YouCtrl | Duration$ Permanent")
                     .reasons.contains("param:Effect.ForgetOnCast.shape"));
    EXPECT_TRUE(parse("DB$ Effect | StaticAbilities$ Cheaper | ForgetOnCast$ Card.YouCtrl | ValidTgts$ Creature")
                    .reasons.contains("param:Effect.ForgetOnCast.shape"));
}

TEST(EffectStaticMultiTest, EffectOwnerIsReadAsAPlayerReference)
{
    const auto ok = [](const char *text) {
        const EffectStaticSpec spec = parse(text);
        EXPECT_EQ(spec.reasons, QStringList{}) << text;
        return spec;
    };
    EXPECT_EQ(
        ok("SP$ Effect | ValidTgts$ Creature | EffectOwner$ TargetedController | StaticAbilities$ Cheaper").ownerWord,
        QString("TargetedController"));
    EXPECT_EQ(ok("DB$ Effect | EffectOwner$ TargetedOwner | StaticAbilities$ Cheaper").ownerWord,
              QString("TargetedOwner")); // the parent link's target
    EXPECT_EQ(
        ok("DB$ Effect | EffectOwner$ Player.Opponent | Duration$ Permanent | StaticAbilities$ Cheaper").ownerWord,
        QString("Player.Opponent"));
    for (const char *word : {"TriggeredPlayer", "TriggeredActivator", "TriggeredTarget", "TriggeredDefendingPlayer"}) {
        EXPECT_EQ(
            ok(QByteArray("DB$ Effect | StaticAbilities$ Cheaper | EffectOwner$ ").append(word).constData()).ownerWord,
            QString(word));
    }
    // "Your" durations are read for the owner.
    EXPECT_TRUE(ok("SP$ Effect | ValidTgts$ Player | EffectOwner$ Targeted | Duration$ UntilYourNextTurn | "
                   "StaticAbilities$ Cheaper")
                    .ownedByTarget);
    EXPECT_EQ(ok("SP$ Effect | ValidTgts$ Creature | EffectOwner$ TargetedOwner | Duration$ UntilYourNextTurn | "
                 "StaticAbilities$ Cheaper")
                  .ownerWord,
              QString("TargetedOwner"));
}

TEST(EffectStaticMultiTest, EffectOwnerFormsTheServerCannotReadStayManual)
{
    // Remembered forms are judged by the chain (a producer must come first; t6_chooser_player_params_b_test).
    for (const char *text :
         {"DB$ Effect | EffectOwner$ Nonsense | StaticAbilities$ Cheaper",
          "DB$ Effect | EffectOwner$ Player.Opponent | RememberObjects$ Remembered | StaticAbilities$ Cheaper",
          "DB$ Effect | ValidTgts$ Creature | EffectOwner$ TriggeredPlayer | StaticAbilities$ Cheaper",
          "DB$ Effect | ValidTgts$ Player | EffectOwner$ TargetedController | StaticAbilities$ Cheaper"}) {
        EXPECT_TRUE(parse(text).reasons.contains("param:Effect.EffectOwner")) << text;
    }
}

namespace
{
EffectStaticSpec parseWith(const QString &line)
{
    return EffectStaticSpec::parse(ScriptAbility::parse("DB$ Effect | StaticAbilities$ Grant"),
                                   QMap<QString, QString>{{"Grant", line}});
}
} // namespace

TEST(EffectStaticContinuousGrants, AddKeywordIsSupported)
{
    const EffectStaticSpec spec = parseWith("Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Flying");
    EXPECT_EQ(spec.reasons, QStringList{});
}

TEST(EffectStaticContinuousGrants, AddPowerToughnessIsSupported)
{
    const EffectStaticSpec spec =
        parseWith("Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 2 | AddToughness$ 2");
    EXPECT_EQ(spec.reasons, QStringList{});
}

TEST(EffectStaticContinuousGrants, AddTypeIsSupported)
{
    const EffectStaticSpec spec = parseWith("Mode$ Continuous | Affected$ Land.YouCtrl | AddType$ Artifact");
    EXPECT_EQ(spec.reasons, QStringList{});
}

TEST(EffectStaticContinuousGrants, AddTypeWithRemoveLandTypesIsSupported)
{
    const EffectStaticSpec spec =
        parseWith("Mode$ Continuous | Affected$ Land.YouCtrl | AddType$ Swamp | RemoveLandTypes$ True");
    EXPECT_EQ(spec.reasons, QStringList{});
}

TEST(EffectStaticContinuousGrants, AddHiddenKeywordCombatIsSupported)
{
    const EffectStaticSpec spec =
        parseWith("Mode$ Continuous | Affected$ Creature.YouCtrl | AddHiddenKeyword$ CARDNAME can't block.");
    EXPECT_EQ(spec.reasons, QStringList{});
}

TEST(EffectStaticContinuousGrants, UnknownHiddenKeywordStaysManual)
{
    const EffectStaticSpec spec =
        parseWith("Mode$ Continuous | Affected$ Creature.YouCtrl | AddHiddenKeyword$ Something odd");
    EXPECT_FALSE(spec.supported());
}

namespace
{
EffectStaticSpec parseLink(const QString &link, const QMap<QString, QString> &svars)
{
    return EffectStaticSpec::parse(ScriptAbility::parse(link), svars);
}
const QMap<QString, QString> kGrantSvars{
    {"Give", "Mode$ Continuous | Affected$ Card.IsRemembered | AddAbility$ Ping | AffectedZone$ Battlefield"},
    {"GiveMana", "Mode$ Continuous | Affected$ Card.IsRemembered | AddAbility$ Tap | AffectedZone$ Battlefield"},
    {"GiveTrig", "Mode$ Continuous | Affected$ Permanent.IsRemembered | AddTrigger$ Watch"},
    {"GiveStatic", "Mode$ Continuous | Affected$ Creature.IsRemembered | AddStaticAbility$ MustAtk"},
    {"Ping", "AB$ DealDamage | Cost$ T | ValidTgts$ Any | NumDmg$ 1"},
    {"Tap", "AB$ Mana | Cost$ T | Produced$ B"},
    {"Watch",
     "Mode$ ChangesZone | ValidCard$ Card.Self | Origin$ Battlefield | Destination$ Graveyard | Execute$ Gain"},
    {"Gain", "DB$ GainLife | LifeAmount$ 1"},
    {"MustAtk", "Mode$ MustAttack | ValidCreature$ Creature.Self"},
    {"Look", "Mode$ Continuous | Affected$ Card.IsRemembered | MayLookAt$ You | AffectedZone$ Exile"},
    {"LookHand", "Mode$ Continuous | AffectedZone$ Hand | Affected$ Card.RememberedPlayerOwn | MayLookAt$ Player"},
    {"PlayHand", "Mode$ Continuous | Affected$ Card.RememberedPlayerOwn | AffectedZone$ Hand | MayPlay$ True"},
    {"Block", "Mode$ Continuous | Affected$ Player.Opponent | DeclaresBlockers$ You"},
    {"Atk", "Mode$ Continuous | Affected$ Player | DeclaresAttackers$ You | DeclaresBlockers$ You"},
    {"Goaded", "Mode$ Continuous | Affected$ Creature.IsRemembered | Goad$ True"},
};
} // namespace

namespace
{
void expectSupported(const QString &link, const QMap<QString, QString> &svars)
{
    const EffectStaticSpec spec = parseLink(link, svars);
    EXPECT_TRUE(spec.reasons.isEmpty()) << spec.reasons.join(",").toStdString() << " FOR " << link.toStdString();
}
} // namespace

TEST(EffectStaticContinuousAbilityGrants, ActivatedManaTriggerAndStaticGrantsAreSupported)
{
    for (const char *svar : {"Give", "GiveMana", "GiveTrig"}) {
        expectSupported(
            QString("DB$ Effect | RememberObjects$ Remembered | StaticAbilities$ %1 | Duration$ Permanent").arg(svar),
            kGrantSvars);
    }
}

TEST(EffectStaticContinuousAbilityGrants, GrantedStaticAndSourceRelativeGrantsStayManual)
{
    const EffectStaticSpec spec = parseLink(
        "DB$ Effect | RememberObjects$ Remembered | StaticAbilities$ GiveStatic | Duration$ Permanent", kGrantSvars);
    EXPECT_FALSE(spec.supported());
    EXPECT_TRUE(spec.reasons.contains("static:grant"));
}

TEST(EffectStaticContinuousLookGrants, MayLookAtAndLiveHandPlayStayManual)
{
    // #2412 made an Effect-hosted look at exiled remembered cards supported (Gustha's Scepter).
    expectSupported("DB$ Effect | RememberObjects$ Remembered | StaticAbilities$ Look | Duration$ Permanent",
                    kGrantSvars);
    // No reader yet for a look permission on hand cards, or a live hand play permission on another player's hand.
    for (const char *link : {"DB$ Effect | ValidTgts$ Opponent | RememberObjects$ Targeted | StaticAbilities$ LookHand",
                             "DB$ Effect | ValidTgts$ Opponent | RememberObjects$ Targeted | StaticAbilities$ "
                             "LookHand,PlayHand"}) {
        const EffectStaticSpec spec = parseLink(link, kGrantSvars);
        EXPECT_FALSE(spec.supported()) << link;
        EXPECT_FALSE(spec.reasons.isEmpty()) << link;
    }
}

TEST(EffectStaticContinuousCombatDuties, GoadAndDeclaresAreSupported)
{
    expectSupported("DB$ Effect | RememberObjects$ Targeted | StaticAbilities$ Goaded | Duration$ UntilHostLeavesPlay",
                    kGrantSvars);
    // DECLARES-COMBAT: the server lets one player declare another's attackers / blockers.
    for (const char *svar : {"Block", "Atk"}) {
        expectSupported(QString("DB$ Effect | StaticAbilities$ %1").arg(svar), kGrantSvars);
    }
}

namespace
{
const QMap<QString, QString> kCastSvars{
    {"NoNoncreature", "Mode$ CantBeCast | ValidCard$ Card.nonCreature | Caster$ Player"},
    {"NoOpp", "Mode$ CantBeCast | ValidCard$ Card.!wasCastFromTheirHand | Caster$ Opponent"},
    {"Mute", "Mode$ CantBeCast | ValidCard$ Instant,Sorcery | Caster$ Player.IsRemembered"},
    {"Named", "Mode$ CantBeCast | ValidCard$ Card.nonLand+NamedCard | Caster$ Opponent"},
    {"Everywhere", "Mode$ CantBeCast | ValidCard$ Card | Caster$ Player | EffectZone$ All"},
    {"Limit", "Mode$ CantBeCast | ValidCard$ Card | Caster$ Player | NumLimitEachTurn$ 1"},
};
} // namespace

TEST(EffectStaticCantBeCast, HostedCantBeCastIsSupported)
{
    for (const char *svar : {"NoNoncreature", "NoOpp", "Limit"}) {
        const EffectStaticSpec spec =
            parseLink(QString("DB$ Effect | StaticAbilities$ %1 | Duration$ UntilYourNextTurn").arg(svar), kCastSvars);
        EXPECT_EQ(spec.reasons, QStringList{}) << svar;
        EXPECT_EQ(spec.statics, QStringList{svar});
    }
}

TEST(EffectStaticCantBeCast, RememberedPlayerCasterNeedsALinkThatRemembersAPlayer)
{
    EXPECT_EQ(
        parseLink("DB$ Effect | ValidTgts$ Player | RememberObjects$ Targeted | StaticAbilities$ Mute", kCastSvars)
            .reasons,
        QStringList{});
    // Nothing remembered, or cards remembered instead of a player: nobody for `Player.IsRemembered` to name.
    EXPECT_FALSE(parseLink("DB$ Effect | StaticAbilities$ Mute", kCastSvars).reasons.isEmpty());
    EXPECT_FALSE(
        parseLink("DB$ Effect | ValidTgts$ Creature | RememberObjects$ Targeted | StaticAbilities$ Mute", kCastSvars)
            .reasons.isEmpty());
}

TEST(EffectStaticCantBeCast, NamedCardReadsTheNameTheSourceStored)
{
    EXPECT_EQ(parseLink("DB$ Effect | StaticAbilities$ Named | Duration$ UntilYourNextTurn", kCastSvars).reasons,
              QStringList{});
}

TEST(EffectStaticCantBeCast, EveryZoneStaysManualWithTheModeReason)
{
    EXPECT_TRUE(
        parseLink("DB$ Effect | StaticAbilities$ Everywhere", kCastSvars).reasons.contains("static:mode.CantBeCast"));
}

TEST(EffectStaticCantBeCast, APrintedStaticStillRefusesTheRememberedCaster)
{
    const CastRestrictionStatic printed = CastRestrictionStatic::parse(ScriptAbility::parse(kCastSvars.value("Mute")));
    EXPECT_FALSE(printed.isSupported());
    EXPECT_TRUE(CastRestrictionStatic::forEffect(ScriptAbility::parse(kCastSvars.value("Mute"))).isSupported());
}
