// t8-083 durations: small single-effect pieces of the end-of-turn cleanup family.
// CopyPermanent `AtEOTTrig$` is the token's own repeating end-step trigger (not the one-shot AtEOT duty),
// `PumpDuration$ UntilYourNextTurn` on a haste pump is the same keyword on the token with a longer buff, and
// `Duration$ End of Turn` is the same spelling of an end-of-turn Effect as EOT. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/copy_spec.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
CopySpec copySpec(const QString &abilityText)
{
    CopySpec spec;
    const ScriptAbility line = ScriptAbility::parse(abilityText);
    EXPECT_TRUE(CopySpec::parse(line, {}, spec)) << abilityText.toStdString();
    return spec;
}

AbilitySupport abilitySupport(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.isEmpty() ? AbilitySupport() : s.abilities[0];
}

bool supported(const char *ability, const char *extra = "")
{
    return abilitySupport(ability, extra).supported;
}

QStringList reasons(const char *ability, const char *extra = "")
{
    return abilitySupport(ability, extra).reasons;
}

/// The granted end-step trigger, checked the way the server offers a trigger on the copy's merged face: the face
/// defines the SVar the trigger's Execute$ names.
QStringList grantedTriggerReasons(const CopySpec &spec)
{
    CardFace face;
    QString triggerText;
    for (const QString &line : spec.grantedAbility.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
        if (line.startsWith(QLatin1String("T:"))) {
            triggerText = line.mid(2);
        } else if (line.startsWith(QLatin1String("SVar:"))) {
            const int colon = line.indexOf(QLatin1Char(':'), 5);
            face.svars.insert(line.mid(5, colon - 5), line.mid(colon + 1));
        }
    }
    if (triggerText.isEmpty()) {
        return {QStringLiteral("no granted trigger")};
    }
    return checkTriggerLine(face, ScriptAbility::parse(triggerText));
}

QStringList effectReasons(const QString &duration, const QString &staticLine)
{
    const QMap<QString, QString> svars{{QStringLiteral("Cheap"), staticLine}};
    const EffectStaticSpec spec = EffectStaticSpec::parse(
        ScriptAbility::parse(QStringLiteral("SP$ Effect | StaticAbilities$ Cheap | Duration$ ") + duration), svars);
    return spec.reasons;
}
} // namespace

TEST(T8_083Durations, CopyPermanentAtEotTrigSacrificeGrantsTheTokensOwnEndStepTrigger)
{
    // Electroduplicate / Kindle the Inner Flame / Minion Reflector / Chandra: the token has "At the beginning of the
    // end step, sacrifice this token", which repeats and follows the token's controller.
    const CopySpec s =
        copySpec(QStringLiteral("SP$ CopyPermanent | ValidTgts$ Creature.YouCtrl | AddKeywords$ Haste | AtEOTTrig$ Sacrifice"));
    EXPECT_TRUE(s.isSupported()) << s.unsupported.join(QLatin1Char(',')).toStdString();
    EXPECT_EQ(s.atEotTrig, QStringLiteral("Sacrifice"));
    EXPECT_TRUE(s.grantedAbility.contains(QStringLiteral("Phase$ End of Turn")));
    EXPECT_TRUE(s.grantedAbility.contains(QStringLiteral("DB$ Sacrifice | SacValid$ Self")));
    EXPECT_TRUE(grantedTriggerReasons(s).isEmpty()) << grantedTriggerReasons(s).join(QLatin1Char(',')).toStdString();
    // The card-level support check reads the same line.
    EXPECT_TRUE(supported("CopyPermanent | ValidTgts$ Creature.YouCtrl | AddKeywords$ Haste | AtEOTTrig$ Sacrifice"));
}

TEST(T8_083Durations, CopyPermanentAtEotTrigExileGrantsAnExileTrigger)
{
    // Heat Shimmer: "At the beginning of the end step, exile this permanent."
    const CopySpec s =
        copySpec(QStringLiteral("SP$ CopyPermanent | ValidTgts$ Creature | AddKeywords$ Haste | AtEOTTrig$ Exile"));
    EXPECT_TRUE(s.isSupported()) << s.unsupported.join(QLatin1Char(',')).toStdString();
    EXPECT_EQ(s.atEotTrig, QStringLiteral("Exile"));
    EXPECT_TRUE(s.grantedAbility.contains(QStringLiteral("Destination$ Exile")));
    EXPECT_TRUE(grantedTriggerReasons(s).isEmpty()) << grantedTriggerReasons(s).join(QLatin1Char(',')).toStdString();
}

TEST(T8_083Durations, CopyPermanentAtEotTrigOtherValuesStayManual)
{
    // Gut Fanatical Priestess says `You_Sacrifice`: not the token's own trigger, so it is not read as Sacrifice.
    const CopySpec you = copySpec(QStringLiteral("DB$ CopyPermanent | Choices$ Card | AtEOTTrig$ You_Sacrifice"));
    EXPECT_EQ(you.unsupported, QStringList{QStringLiteral("param:CopyPermanent.AtEOTTrig")});
    // Clone has no AtEOTTrig key at all.
    const CopySpec clone = copySpec(QStringLiteral("DB$ Clone | Choices$ Creature | AtEOTTrig$ Sacrifice"));
    EXPECT_EQ(clone.unsupported, QStringList{QStringLiteral("param:Clone.AtEOTTrig")});
    // Nothing is granted for a refused value.
    EXPECT_TRUE(you.grantedAbility.isEmpty());
}

TEST(T8_083Durations, EffectDurationEndOfTurnSpellingMatchesEot)
{
    // Valiant Farewell writes `Duration$ End of Turn`: the same end-of-turn Effect as EOT.
    const QString staticLine = QStringLiteral("Mode$ Continuous | Affected$ Card.Self | AddKeyword$ Flying");
    EXPECT_EQ(effectReasons(QStringLiteral("EOT"), staticLine), QStringList{});
    EXPECT_EQ(effectReasons(QStringLiteral("End of Turn"), staticLine), QStringList{});
}

TEST(T8_083Durations, CopyPermanentHasteUntilYourNextTurn)
{
    // Offspring's Revenge: the token stays; only its haste lasts until your next turn.
    const CopySpec s = copySpec(QStringLiteral("DB$ CopyPermanent | Defined$ Remembered | SetPower$ 1 | SetToughness$ 1 | "
                                               "PumpKeywords$ Haste | PumpDuration$ UntilYourNextTurn"));
    EXPECT_TRUE(s.isSupported()) << s.unsupported.join(QLatin1Char(',')).toStdString();
    EXPECT_TRUE(s.pumpIsHasteUntilNextTurn());
    EXPECT_FALSE(s.pumpIsHasteUntilEot());
    // Without the haste pump the token's lifetime is not a duration the server ends.
    EXPECT_TRUE(reasons("CopyPermanent | ValidTgts$ Creature | PumpKeywords$ Flying | PumpDuration$ UntilYourNextTurn")
                    .contains(QStringLiteral("duration:CopyPermanent")));
}
