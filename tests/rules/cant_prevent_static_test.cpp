/** @file cant_prevent_static_test.cpp
 *  @brief `Mode$ CantPreventDamage`: parsing, the support check, and the Effect form with damage in the same spell.
 *  @ingroup Tests
 */

#include <QFile>
#include <QFileInfo>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/rules/cant_prevent_static.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/link_condition.h>
#include <libcockatrice/rules/script_support.h>

using rules::CantPreventStatic;
using rules::ScriptAbility;

namespace
{
CantPreventStatic parse(const QString &params)
{
    return CantPreventStatic::parse(ScriptAbility::parse("Mode$ CantPreventDamage" + params));
}

/// The reasons the Effect @p line stays manual, with `ST` a plain static and @p svars besides.
QStringList effect(const QString &line, QMap<QString, QString> svars = {})
{
    if (!svars.contains("ST")) {
        svars.insert("ST", "Mode$ CantPreventDamage | Description$ Damage can't be prevented this turn.");
    }
    return rules::EffectStaticSpec::parse(ScriptAbility::parse(line), svars).reasons;
}

const QStringList kSameResolve{"static:CantPreventDamage:damage-in-same-resolve"};
} // namespace

TEST(CantPreventStaticTest, ReadsTheFourForms)
{
    const auto plain = parse(" | Description$ Damage can't be prevented.");
    EXPECT_TRUE(plain.supported() && !plain.combatOnly);
    EXPECT_EQ(plain.source, CantPreventStatic::Any);
    const auto combat = parse(" | IsCombat$ True");
    EXPECT_TRUE(combat.supported() && combat.combatOnly);
    const auto self = parse(" | ValidSource$ Card.Self");
    EXPECT_TRUE(self.supported() && !self.combatOnly);
    EXPECT_EQ(self.source, CantPreventStatic::Self);
    const auto yours = parse(" | IsCombat$ True | ValidSource$ Creature.YouCtrl");
    EXPECT_TRUE(yours.supported() && yours.combatOnly);
    EXPECT_EQ(yours.source, CantPreventStatic::YourCreatures);
    EXPECT_FALSE(CantPreventStatic::parse(ScriptAbility::parse("Mode$ CantGainLife")).present);
}

TEST(CantPreventStaticTest, AnythingElseIsManual)
{
    for (const char *params : {" | IsCombat$ False", " | ValidSource$ Creature.YouCtrl",
                               " | ValidSource$ Creature.OppCtrl | IsCombat$ True", " | ValidSource$ Spell.Self",
                               " | ValidSource$ Spell.Self | EffectZone$ Graveyard", " | Affected$ Creature.OppCtrl"}) {
        EXPECT_TRUE(parse(params).present) << params;
        EXPECT_FALSE(parse(params).supported()) << params;
    }
    // automated by #1805: a spell's own line on the stack.
    const auto stack = parse(" | ValidSource$ Spell.Self | EffectZone$ Stack");
    EXPECT_TRUE(stack.supported());
    EXPECT_TRUE(stack.stackOnly);
    EXPECT_EQ(stack.source, CantPreventStatic::Self);
}

TEST(CantPreventStaticTest, EffectForm)
{
    EXPECT_EQ(effect("SP$ Effect | StaticAbilities$ ST"), QStringList{});
    EXPECT_EQ(effect("DB$ Effect | StaticAbilities$ ST"), QStringList{});
    EXPECT_EQ(effect("SP$ Effect | StaticAbilities$ ST", {{"ST", "Mode$ CantPreventDamage | ValidSource$ Card.Self"}}),
              QStringList{"static:CantPreventDamage:source:Card.Self"});
    EXPECT_EQ(effect("SP$ Effect | StaticAbilities$ ST | RememberObjects$ Remembered",
                     {{"ST", "Mode$ CantPreventDamage | Affected$ Creature.IsRemembered"}}),
              QStringList{});
}

TEST(CantPreventStaticTest, AffectedRemembered)
{
    const auto remembered = parse(" | Affected$ Creature.IsRemembered");
    EXPECT_TRUE(remembered.supported());
    EXPECT_TRUE(remembered.affectedRemembered);
    const QMap<QString, QString> svars{{"ST", "Mode$ CantPreventDamage | Affected$ Creature.IsRemembered"}};
    EXPECT_EQ(effect("DB$ Effect | RememberObjects$ Targeted | StaticAbilities$ ST", svars), QStringList{});
    // With nothing remembered the line names nothing.
    EXPECT_FALSE(effect("DB$ Effect | StaticAbilities$ ST", svars).isEmpty());
    EXPECT_TRUE(rules::effectStopsAllPrevention(ScriptAbility::parse("DB$ Effect | StaticAbilities$ ST"),
                                                {{"ST", "Mode$ CantPreventDamage"}}));
    EXPECT_FALSE(rules::effectStopsAllPrevention(
        ScriptAbility::parse("DB$ Effect | RememberObjects$ Targeted | StaticAbilities$ ST"), svars));
}

TEST(CantPreventStaticTest, AffectedRememberedWithSpellDamageStaysManual)
{
    const QMap<QString, QString> svars{{"ST", "Mode$ CantPreventDamage | Affected$ Creature.IsRemembered"},
                                       {"Dmg", "DB$ DealDamage | ValidTgts$ Any | NumDmg$ 3"}};
    EXPECT_EQ(effect("SP$ Effect | RememberObjects$ Targeted | StaticAbilities$ ST | SubAbility$ Dmg", svars),
              kSameResolve);
    EXPECT_EQ(effect("DB$ Effect | RememberObjects$ Targeted | StaticAbilities$ ST | SubAbility$ Dmg", svars),
              kSameResolve);
}

TEST(CantPreventStaticTest, DamageInTheSameSpell)
{
    const QMap<QString, QString> damage{{"Dmg", "DB$ DealDamage | ValidTgts$ Any | NumDmg$ 3"}};
    EXPECT_EQ(effect("SP$ Effect | StaticAbilities$ ST | SubAbility$ Dmg", damage), QStringList{});
    // A mode (or any non-spell link) is read the same way: the spell's own damage after the Effect in the same resolve.
    EXPECT_EQ(effect("DB$ Effect | StaticAbilities$ ST | SubAbility$ Dmg", damage), QStringList{});
    // Damage elsewhere on the face may resolve with the link: that stays manual.
    EXPECT_EQ(effect("DB$ Effect | StaticAbilities$ ST", damage), kSameResolve);
    EXPECT_TRUE(effect("DB$ Effect | StaticAbilities$ ST | SubAbility$ Dmg | ConditionPresent$ Creature", damage)
                    .contains(kSameResolve.first()));
    // What the server can't tell before the spell resolves stays manual.
    EXPECT_TRUE(effect("SP$ Effect | StaticAbilities$ ST | SubAbility$ Dmg | Condition$ Kicked", damage)
                    .contains(kSameResolve.first()));
    EXPECT_EQ(effect("SP$ Effect | StaticAbilities$ ST | SubAbility$ Dmg",
                     {{"Dmg", "DB$ DealDamage | ValidTgts$ Any | NumDmg$ 3 | DamageSource$ Targeted"}}),
              kSameResolve);
    EXPECT_EQ(
        effect("SP$ Effect | StaticAbilities$ ST | SubAbility$ Each",
               {{"Each", "DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ Dmg"}, {"Dmg", damage["Dmg"]}}),
        kSameResolve);
}

TEST(CantPreventStaticTest, PreventionStopper)
{
    rules::CardFace face;
    face.svars = {{"ST", "Mode$ CantPreventDamage"}, {"Dmg", "DB$ DealDamage | ValidTgts$ Any | NumDmg$ 3"}};
    face.abilities = {ScriptAbility::parse("SP$ Effect | StaticAbilities$ ST | SubAbility$ Dmg")};
    EXPECT_EQ(rules::preventionStopper(face), &face.abilities.first());
    // Every condition of the shared Condition* family is left to the caller (stopsPreventionItself), which measures
    // it with the resolver's LinkGate. Since #1921 that includes any named Condition$ on a spell; one the gate
    // can't read carries a reason, so the caller's check fails and the spell stops nothing.
    face.abilities = {ScriptAbility::parse(
        "SP$ Effect | StaticAbilities$ ST | SubAbility$ Dmg | ConditionPresent$ Creature.YouCtrl+powerGE4")};
    EXPECT_EQ(rules::preventionStopper(face), &face.abilities.first());
    face.abilities = {ScriptAbility::parse("SP$ Effect | StaticAbilities$ ST | SubAbility$ Dmg | Condition$ Odd")};
    EXPECT_EQ(rules::preventionStopper(face), &face.abilities.first());
    EXPECT_FALSE(rules::LinkGate::parse(face.abilities.first()).reasons.isEmpty());
    face.abilities = {ScriptAbility::parse("SP$ Effect | StaticAbilities$ ST | SubAbility$ Dmg")};
    face.svars["ST"] = "Mode$ CantPreventDamage | IsCombat$ True";
    EXPECT_EQ(rules::preventionStopper(face), nullptr);
    face.svars["ST"] = "Mode$ CantGainLife | ValidPlayer$ Player";
    EXPECT_EQ(rules::preventionStopper(face), nullptr);
    face.abilities = {ScriptAbility::parse("SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3")};
    EXPECT_EQ(rules::preventionStopper(face), nullptr);
}

TEST(CantPreventStaticTest, CharmModeStopsPrevention)
{
    rules::CardFace face;
    face.svars = {{"ST", "Mode$ CantPreventDamage"},
                  {"Stop", "DB$ Effect | StaticAbilities$ ST | SubAbility$ Dmg"},
                  {"Dmg", "DB$ DealDamage | ValidTgts$ Any | NumDmg$ 3"},
                  {"Other", "DB$ GainLife | LifeAmount$ 2"}};
    face.abilities = {ScriptAbility::parse("SP$ Charm | Choices$ Stop,Other")};
    EXPECT_TRUE(rules::charmModeStopsPrevention(face));
    const QStringList stop{"Stop"};
    const QStringList dmg{"Other"};
    EXPECT_TRUE(rules::charmModeStopsPrevention(face, &stop));
    EXPECT_FALSE(rules::charmModeStopsPrevention(face, &dmg));
    face.svars["ST"] = "Mode$ CantPreventDamage | IsCombat$ True";
    EXPECT_FALSE(rules::charmModeStopsPrevention(face));
    face.abilities = {ScriptAbility::parse("SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3")};
    EXPECT_FALSE(rules::charmModeStopsPrevention(face));
}

// The real scripts, when the cardsfolder is set: none may keep the plain static as a reason, and what else keeps a card
// manual is printed.
TEST(CantPreventStaticTest, RealScripts)
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    if (folder.isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER is not set";
    }
    for (const char *name : {"a/alchemists_gambit",
                             "b/banefire",
                             "b/bonecrusher_giant_stomp",
                             "c/call_in_a_professional",
                             "d/demonfire",
                             "e/everlasting_torment",
                             "e/excruciator",
                             "f/fear_fire_foes",
                             "f/flaring_pain",
                             "f/frenzied_baloth",
                             "i/impractical_joke",
                             "i/insult_injury",
                             "i/isengard_unleashed",
                             "k/kevin_questing_dragon",
                             "l/leyline_of_punishment",
                             "m/malignus",
                             "p/pyrewood_gearhulk",
                             "q/questing_beast",
                             "rebalanced/a-ready_to_rumble",
                             "s/skullcrack",
                             "s/spider_punk",
                             "s/sunspine_lynx",
                             "u/unstable_footing",
                             "w/whippoorwill",
                             "w/wild_slash"}) {
        QFile file(folder + "/" + name + ".txt");
        if (!file.open(QIODevice::ReadOnly)) {
            continue;
        }
        const rules::CardScript script = rules::CardScript::parse(QString::fromUtf8(file.readAll()));
        for (const rules::CardFace &face : script.faces) {
            const rules::FaceSupport support = rules::checkSupport(face);
            QStringList why = support.vetoReasons;
            for (const rules::AbilitySupport &ability : support.abilities) {
                why += ability.reasons;
            }
            std::cout << "[card] " << face.name.toStdString() << ": " << why.join(", ").toStdString() << "\n";
            EXPECT_FALSE(why.contains("static:CantPreventDamage")) << name;
            EXPECT_FALSE(why.contains("static:mode.CantPreventDamage")) << name;
        }
    }
}
