// T6U-TRIGGER-C: trigger parameters and trigger selectors no earlier slice owned.
// Scripts are made-up cards written in Forge's script syntax.

#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_mode.h>
#include <libcockatrice/rules/trigger_spec.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
CardFace faceOf(const char *lines)
{
    return CardScript::parse(QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Bear\nPT:1/1\n") +
                             QString::fromLatin1(lines))
        .faces[0];
}

QStringList triggerReasons(const char *lines, int index = 0)
{
    const CardFace face = faceOf(lines);
    if (index >= face.triggers.size()) {
        return {QStringLiteral("(no trigger)")};
    }
    // checkSupport allows a `Static$ True` line to run without the stack; checkTriggerLine alone does not.
    for (const AbilitySupport &a : checkSupport(face).abilities) {
        if (a.source == QStringLiteral("T:") + QString::number(index)) {
            return a.reasons;
        }
    }
    return checkTriggerLine(face, face.triggers[index]);
}

QStringList paramReasons(const char *mode)
{
    return TriggerSpec::parse(ScriptAbility::parse(QStringLiteral("Mode$ ") + QString::fromLatin1(mode))).unsupported;
}

struct Case
{
    const char *name;
    const char *lines;
};

TriggerSpec specOf(const char *mode)
{
    return TriggerSpec::parse(ScriptAbility::parse(QStringLiteral("Mode$ ") + QString::fromLatin1(mode)));
}

/// The rule of mode @p modeName that listens for @p event, asked about @p context.
bool eventMatches(const char *modeName, TriggerSpec::Event event, const TriggerSpec &spec, const TriggerContext &ctx)
{
    for (const TriggerMode &m : TriggerModeRegistry::instance().modes()) {
        if (m.name != QLatin1String(modeName)) {
            continue;
        }
        for (const TriggerEventRule &e : m.events) {
            if (e.event == event) {
                return e.matches(spec, ctx);
            }
        }
    }
    ADD_FAILURE() << "no rule for " << modeName;
    return false;
}

} // namespace

TEST(T6uTriggerC, TurnBeginStaticResetsAnSVarWithoutTheStack)
{
    // A turn-start reset runs without the stack: StoreSVar with a literal asks nothing.
    EXPECT_EQ(triggerReasons("T:Mode$ TurnBegin | Execute$ TrigReset | Static$ True\n"
                             "SVar:TrigReset:DB$ StoreSVar | SVar$ Foo | Type$ Number | Expression$ 0\n"),
              QStringList{});
    // A store whose expression the server cannot read keeps the static manual.
    const QStringList unread =
        triggerReasons("T:Mode$ TurnBegin | Execute$ TrigReset | Static$ True\n"
                       "SVar:TrigReset:DB$ StoreSVar | SVar$ Foo | Type$ Number | Expression$ Count$YourLifeTotal\n");
    EXPECT_TRUE(unread.contains(QStringLiteral("trigger-param:TurnBegin.Static")));
}

TEST(T6uTriggerC, SpellCasterActiveOpponentReadsTheTurn)
{
    // `Player.Opponent+Active`: the caster is an opponent and the turn player (Forge's property list).
    const TriggerSpec spec = specOf("SpellCast | ValidCard$ Card | ValidActivatingPlayer$ Player.Opponent+Active | "
                                    "Execute$ TrigDraw");
    EXPECT_TRUE(spec.unsupported.isEmpty());
    EXPECT_TRUE(spec.activatorActive);
    TriggerContext ctx;
    ctx.turnPlayerKnown = true;
    ctx.casterIsTurnPlayer = true;
    ctx.casterIsController = false; // an opponent of the watcher's controller
    EXPECT_TRUE(eventMatches("SpellCast", TriggerSpec::Event::SpellCast, spec, ctx));
    // A caster who is not the turn player, or the watcher's own controller, does not match.
    ctx.casterIsTurnPlayer = false;
    EXPECT_FALSE(eventMatches("SpellCast", TriggerSpec::Event::SpellCast, spec, ctx));
    ctx.casterIsTurnPlayer = true;
    ctx.casterIsController = true;
    EXPECT_FALSE(eventMatches("SpellCast", TriggerSpec::Event::SpellCast, spec, ctx));
    // No known turn player: nothing is offered rather than guessed.
    ctx.turnPlayerKnown = false;
    EXPECT_FALSE(eventMatches("SpellCast", TriggerSpec::Event::SpellCast, spec, ctx));
}

TEST(T6uTriggerC, SpellCopyCasterReadsTheEnchantedPlayer)
{
    // `Player.EnchantedBy` on SpellCopy: the watcher is an Aura and the copier is the player it enchants.
    const TriggerSpec spec = specOf("SpellCopy | ValidActivatingPlayer$ Player.EnchantedBy | Execute$ TrigDraw");
    EXPECT_TRUE(spec.unsupported.isEmpty());
    EXPECT_TRUE(spec.activatorEnchantedBy);
    TriggerContext ctx;
    ctx.casterIsEnchantedPlayer = true;
    EXPECT_TRUE(eventMatches("SpellCopy", TriggerSpec::Event::SpellCopy, spec, ctx));
    ctx.casterIsEnchantedPlayer = false;
    EXPECT_FALSE(eventMatches("SpellCopy", TriggerSpec::Event::SpellCopy, spec, ctx));
}

TEST(T6uTriggerC, DamageSourceSpellBaseMatchesOnlyAStackObject)
{
    // `Spell.Instant+YouCtrl` on a damage source: the Spell base is a spell on the stack, not a card elsewhere.
    const CardFace face = faceOf("T:Mode$ DamageDone | ValidSource$ Spell.Instant+YouCtrl | ValidTarget$ Player | "
                                 "Execute$ TrigDraw\n"
                                 "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n");
    const TriggerSpec spec = TriggerSpec::parse(face.triggers[0]);
    EXPECT_TRUE(spec.unsupported.isEmpty());
    TriggerContext ctx;
    ctx.damageToPlayer = true;
    ctx.facts.onStackZone = true;
    ctx.facts.typesKnown = true;
    ctx.facts.types = {QStringLiteral("Instant")};
    ctx.facts.youControl = true;
    EXPECT_TRUE(eventMatches("DamageDone", TriggerSpec::Event::DamageDone, spec, ctx));
    // The same card seen off the stack (in a graveyard) is not a spell.
    ctx.facts.onStackZone = false;
    EXPECT_FALSE(eventMatches("DamageDone", TriggerSpec::Event::DamageDone, spec, ctx));
    // Someone else's instant does not match `YouCtrl`.
    ctx.facts.onStackZone = true;
    ctx.facts.youControl = false;
    EXPECT_FALSE(eventMatches("DamageDone", TriggerSpec::Event::DamageDone, spec, ctx));
}

TEST(T6uTriggerCDiag, PrintTriggerReasons)
{
    const Case cases[] = {
        {"TurnBegin Static StoreSVar",
         "T:Mode$ TurnBegin | Execute$ TrigReset | Static$ True\n"
         "SVar:TrigReset:DB$ StoreSVar | SVar$ Foo | Type$ Number | Expression$ 0\n"},
        {"TurnFaceUp Static Draw",
         "T:Mode$ TurnFaceUp | ValidCard$ Permanent.inZoneBattlefield | ValidCause$ SpellAbility.YouCtrl | Execute$ "
         "TrigDraw | Static$ True\n"
         "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n"},
        {"Taps ValidActivatingPlayer",
         "T:Mode$ Taps | ValidActivatingPlayer$ You | ValidCard$ Artifact.YouCtrl | TriggerZones$ Command | Execute$ "
         "TrigDraw\n"
         "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n"},
        {"Untaps TriggerController",
         "T:Mode$ Untaps | ValidCard$ Card.EffectSource | Execute$ TrigDraw | TriggerZones$ Command | "
         "TriggerController$ TriggeredCardController\n"
         "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n"},
        {"SpellCast Opponent+Active",
         "T:Mode$ SpellCast | ValidCard$ Card | ValidActivatingPlayer$ Player.Opponent+Active | Execute$ TrigDraw\n"
         "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n"},
        {"SpellCopy EnchantedBy",
         "T:Mode$ SpellCopy | ValidActivatingPlayer$ Player.EnchantedBy | Execute$ TrigDraw\n"
         "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n"},
        {"SpellCast ValidSA Warp",
         "T:Mode$ SpellCast | ValidCard$ Card | ValidSA$ Spell.Warp | ValidActivatingPlayer$ You | Execute$ TrigDraw\n"
         "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n"},
        {"SpellCast ValidSA Modal",
         "T:Mode$ SpellCast | ValidActivatingPlayer$ You | ValidSA$ Spell.Modal | Execute$ TrigDraw\n"
         "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n"},
        {"SpellCast ValidSA numTargets",
         "T:Mode$ SpellCast | ValidSA$ Spell.numTargets GE1 | ValidActivatingPlayer$ You | Execute$ TrigDraw\n"
         "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n"},
        {"SpellCast ValidSAonCard ManaSpent LTX",
         "T:Mode$ SpellCast | ValidCard$ Card | ValidSAonCard$ Spell.ManaSpent LTX | ValidActivatingPlayer$ You | "
         "Execute$ TrigDraw\n"
         "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n"},
        {"SpellCast BorderColorSilver",
         "T:Mode$ SpellCast | ValidCard$ Card.BorderColorSilver | ValidActivatingPlayer$ You | Execute$ TrigDraw\n"
         "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n"},
        {"SpellCast SharesCMCWith Imprinted",
         "T:Mode$ SpellCast | ValidCard$ Card.SharesCMCWith Imprinted.ExiledWithSource | Execute$ TrigDraw\n"
         "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n"},
        {"SpellCast cmcEQChosen",
         "T:Mode$ SpellCast | ValidCard$ Card.cmcEQChosen | ValidActivatingPlayer$ Opponent | Execute$ TrigDraw\n"
         "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n"},
        {"SpellCast powerEQX",
         "T:Mode$ SpellCast | ValidCard$ Card.powerEQX | ValidActivatingPlayer$ You | Execute$ TrigDraw\n"
         "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n"},
        {"SpellCast Doctor,withDoctor'sCompanion",
         "T:Mode$ SpellCast | ValidCard$ Doctor,Creature.withDoctor's companion | ValidActivatingPlayer$ You | "
         "Execute$ TrigDraw\n"
         "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n"},
        {"SpellCast Instant.cmcGTX",
         "T:Mode$ SpellCast | ValidCard$ Instant.cmcGTX | ValidActivatingPlayer$ You | Execute$ TrigDraw\n"
         "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n"},
        {"DamageDone Spell.Instant+YouCtrl",
         "T:Mode$ DamageDone | ValidSource$ Spell.Instant+YouCtrl | ValidTarget$ Player | Execute$ TrigDraw\n"
         "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n"},
        {"Drawn NamedCard+OwnedBy Player.Chosen",
         "T:Mode$ Drawn | ValidCard$ Card.NamedCard+OwnedBy Player.Chosen | Execute$ TrigDraw\n"
         "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n"},
        {"Drawn OwnedBy Player.EnchantedBy",
         "T:Mode$ Drawn | ValidCard$ Card.OwnedBy Player.EnchantedBy | Execute$ TrigDraw\n"
         "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n"},
        {"Drawn OwnedBy Opponent.!Active",
         "T:Mode$ Drawn | ValidCard$ Card.OwnedBy Opponent.!Active | Execute$ TrigDraw\n"
         "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n"},
        {"BecomesTarget ValidSource Activated",
         "T:Mode$ BecomesTargetOnce | ValidTarget$ Creature.YouCtrl | ValidSource$ Activated | Execute$ TrigDraw\n"
         "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n"},
        {"BecomesTarget ValidSource Activated.Creature+Other+namedGoblin",
         "T:Mode$ BecomesTarget | ValidSource$ Activated.Creature+Other+namedGoblin Artisans | ValidTarget$ Spell | "
         "Execute$ TrigDraw\n"
         "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n"},
        {"SpellCast GameActivationLimit",
         "T:Mode$ SpellCast | ValidCard$ Card.YouCtrl | ValidActivatingPlayer$ You | Execute$ TrigDraw | "
         "GameActivationLimit$ 1\n"
         "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n"},
        {"TurnFaceUp GameActivationLimit",
         "T:Mode$ TurnFaceUp | ValidCard$ Card.Self | Execute$ TrigDraw | GameActivationLimit$ 1\n"
         "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n"},
        {"Taps Teamwork",
         "T:Mode$ Taps | ValidCard$ Card.Self | Teamwork$ True | Execute$ TrigDraw\n"
         "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n"},
    };
    for (const Case &c : cases) {
        std::cout << "DIAG " << c.name << " -> " << triggerReasons(c.lines).join(QLatin1String(" | ")).toStdString()
                  << "\n";
    }
    {
        const TriggerSpec s =
            TriggerSpec::parse(ScriptAbility::parse(QStringLiteral("Mode$ TurnBegin | Execute$ TrigReset | Static$ True")));
        std::cout << "DIAG spec staticCleanup=" << s.staticCleanup << " staticRuns=" << s.staticRuns
                  << " unsupported=" << s.unsupported.join(QLatin1String(" | ")).toStdString() << "\n";
        const CardFace face = faceOf("T:Mode$ TurnBegin | Execute$ TrigReset | Static$ True\n"
                                     "SVar:TrigReset:DB$ StoreSVar | SVar$ Foo | Type$ Number | Expression$ 0\n");
        const FaceSupport support = checkSupport(face);
        for (const AbilitySupport &a : support.abilities) {
            std::cout << "DIAG face " << a.api.toStdString() << " supported=" << a.supported
                      << " reasons=" << a.reasons.join(QLatin1String(" | ")).toStdString() << "\n";
        }
    }
    const Case paramCases[] = {
        {"SpellCast OptionalDecider TriggeredActivator",
         "SpellCast | OptionalDecider$ TriggeredActivator | Execute$ X"},
        {"TapsForMana OptionalDecider TriggeredCardController",
         "TapsForMana | OptionalDecider$ TriggeredCardController | Execute$ X"},
    };
    for (const Case &c : paramCases) {
        std::cout << "DIAG " << c.name << " -> " << paramReasons(c.lines).join(QLatin1String(" | ")).toStdString()
                  << "\n";
    }
}

TEST(T6uTriggerCDiag, PrintSelectorReasons)
{
    const char *selectors[] = {
        "Card.BorderColorSilver",
        "Card.SharesCMCWith Imprinted.ExiledWithSource",
        "Card.SharesColorWith Imprinted.ExiledWithSource",
        "Card.cmcEQChosen",
        "Card.powerEQChosen",
        "Card.powerEQX",
        "Doctor",
        "Creature.Doctor",
        "Creature.withDoctor's companion",
        "Instant.cmcGTX",
        "Instant.cmcLEX",
        "Player.attackedYouTheirLastTurn",
        "Spell.Instant+YouCtrl",
        "Instant.YouCtrl",
        "Card.NamedCard+OwnedBy Player.Chosen",
        "Card.NamedCard",
        "Card.OwnedBy Player.Chosen",
        "Card.OwnedBy Opponent.!Active",
        "Card.OwnedBy Opponent",
        "Card.OwnedBy Player.EnchantedBy",
        "Activated",
        "Activated.Creature+Other+namedGoblin Artisans",
        "Card.EffectSource",
    };
    for (const char *text : selectors) {
        const ValidSelector s = ValidSelector::parse(QString::fromLatin1(text));
        std::cout << "SEL " << text << " -> " << s.unsupported.join(QLatin1String(" | ")).toStdString() << "\n";
    }
}
