// T6U-TRIGGER-C: trigger parameters and trigger selectors no earlier slice owned.
// Scripts are made-up cards written in Forge's script syntax.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_mode.h>
#include <libcockatrice/rules/trigger_spec.h>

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
    // #2170: away from the stack Forge's `Spell` base is an instant or sorcery card, so the same card seen in a
    // graveyard still matches.
    ctx.facts.onStackZone = false;
    EXPECT_TRUE(eventMatches("DamageDone", TriggerSpec::Event::DamageDone, spec, ctx));
    // An ability on the stack is never a spell.
    ctx.facts.onStackZone = true;
    ctx.facts.abilityOnStack = true;
    EXPECT_FALSE(eventMatches("DamageDone", TriggerSpec::Event::DamageDone, spec, ctx));
    ctx.facts.abilityOnStack = false;
    // Someone else's instant does not match `YouCtrl`.
    ctx.facts.youControl = false;
    EXPECT_FALSE(eventMatches("DamageDone", TriggerSpec::Event::DamageDone, spec, ctx));
}

TEST(T6uTriggerC, UntapsTriggerControllerIsReadForYourOwnCards)
{
    // TriggerController$ TriggeredCardController on a card you control is the watcher's controller: read.
    EXPECT_TRUE(triggerReasons("T:Mode$ Untaps | ValidCard$ Creature.YouCtrl | Execute$ TrigDraw | "
                               "TriggerController$ TriggeredCardController\n"
                               "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n")
                    .isEmpty());
    // A card that could belong to another player keeps an ordinary offer manual.
    EXPECT_EQ(triggerReasons("T:Mode$ Untaps | ValidCard$ Creature | Execute$ TrigDraw | "
                             "TriggerController$ TriggeredCardController\n"
                             "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n"),
              QStringList{QStringLiteral("trigger-param:Untaps.TriggerController")});
    // Any other controller word stays manual too.
    EXPECT_EQ(triggerReasons("T:Mode$ Untaps | ValidCard$ Creature.YouCtrl | Execute$ TrigDraw | "
                             "TriggerController$ Player\n"
                             "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n"),
              QStringList{QStringLiteral("trigger-param:Untaps.TriggerController")});
}
