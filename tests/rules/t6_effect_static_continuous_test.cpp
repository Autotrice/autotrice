/** @file t6_effect_static_continuous_test.cpp
 *  @brief T6 Effect-hosted Continuous statics, second pass: an informational keyword a zone grant carries, and a
 *         type-changing P/T static whose selector tests no type. The prevention sentences the damage path knows are
 *         read from a battlefield grant; any other sentence stays manual.
 *         Made-up SVars.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/effects/effect_static.h>

using namespace rules;

namespace
{
EffectStaticSpec parse(const QString &link, const QMap<QString, QString> &svars)
{
    return EffectStaticSpec::parse(ScriptAbility::parse(link), svars);
}

EffectStaticSpec parseOne(const QString &staticLine)
{
    return parse(QStringLiteral("DB$ Effect | StaticAbilities$ ST"), {{QStringLiteral("ST"), staticLine}});
}

QString joined(const EffectStaticSpec &spec)
{
    return spec.reasons.join(QLatin1Char(','));
}

bool hasPrefix(const QStringList &reasons, const QString &prefix)
{
    for (const QString &reason : reasons) {
        if (reason.startsWith(prefix)) {
            return true;
        }
    }
    return false;
}
} // namespace

TEST(T6EffectStaticContinuous, PreventionSentenceKeywordOnBattlefieldIsRead)
{
    // Hunter's Ambush / Undergrowth: the damage check (effectPreventsDamage) reads these sentences from the keywords
    // the affected permanent has, granted ones included.
    const auto specFor = [](const char *sentence) {
        return parseOne(QStringLiteral("Mode$ Continuous | AffectedZone$ Battlefield | Affected$ "
                                       "Creature.nonGreen | AddKeyword$ ") +
                        QString::fromLatin1(sentence));
    };
    for (const char *sentence : {"Prevent all combat damage that would be dealt by CARDNAME.",
                                 "Prevent all damage that would be dealt by CARDNAME."}) {
        const EffectStaticSpec spec = specFor(sentence);
        EXPECT_TRUE(spec.supported()) << sentence << ' ' << joined(spec).toStdString();
    }
    // A sentence the damage check doesn't know stays manual.
    const EffectStaticSpec other = specFor("Prevent all damage that would be dealt by Goblins.");
    EXPECT_FALSE(other.supported());
    EXPECT_TRUE(hasPrefix(other.reasons, QStringLiteral("static:keyword"))) << joined(other).toStdString();
}

TEST(T6EffectStaticContinuous, PreventionSentenceOutsideTheBattlefieldStaysManual)
{
    // A graveyard line has no permanent the damage path reads a granted prevention from, and the zone reader has
    // no reader for the sentence.
    const EffectStaticSpec spec = parseOne(
        QStringLiteral("Mode$ Continuous | AffectedZone$ Graveyard | Affected$ Card | AddKeyword$ Prevent all combat "
                       "damage that would be dealt by CARDNAME."));
    EXPECT_FALSE(spec.supported());
    EXPECT_TRUE(hasPrefix(spec.reasons, QStringLiteral("static:zone-keyword"))) << joined(spec).toStdString();
}

TEST(T6EffectStaticContinuous, InformationalKeywordInAGraveyardZoneGrantIsSupported)
{
    // Wrenn and Six: Retrace in a graveyard is informational (GRANTED-INFO): no server reader runs it, the player
    // applies it by hand, so the zone grant is carried rather than refused.
    const EffectStaticSpec spec = parseOne(QStringLiteral(
        "Mode$ Continuous | AffectedZone$ Graveyard | Affected$ Instant.YouOwn,Sorcery.YouOwn | AddKeyword$ Retrace"));
    EXPECT_TRUE(spec.supported()) << joined(spec).toStdString();
}

TEST(T6EffectStaticContinuous, AGraveyardKeywordItsReaderCannotRunStaysManual)
{
    const EffectStaticSpec spec = parseOne(
        QStringLiteral("Mode$ Continuous | AffectedZone$ Graveyard | Affected$ Creature.YouOwn | AddKeyword$ Trample"));
    EXPECT_FALSE(spec.supported());
    EXPECT_TRUE(hasPrefix(spec.reasons, QStringLiteral("static:zone-keyword"))) << joined(spec).toStdString();
}

TEST(T6EffectStaticContinuous, SetPtAndTypesOnRememberedCardsIsSupported)
{
    // Liege of the Tangle / Sauron, Dino Devotee: the remembered permanent becomes an 8/8 green Elemental. Its
    // selector (`Card.IsRemembered`) tests no type, so the type change cannot alter what the line affects; the
    // server reads the Set P/T, the type grant with RemoveCreatureTypes and the SetColor from an Effect static.
    const EffectStaticSpec spec =
        parse(QStringLiteral("DB$ Effect | RememberObjects$ Targeted | StaticAbilities$ ST"),
              {{QStringLiteral("ST"),
                QStringLiteral("Mode$ Continuous | Affected$ Card.IsRemembered | SetPower$ 8 | SetToughness$ 8 | "
                               "AddType$ Creature & Elemental | RemoveCreatureTypes$ True | SetColor$ Green")}});
    EXPECT_TRUE(spec.supported()) << joined(spec).toStdString();
}

TEST(T6EffectStaticContinuous, ATypeChangeWhoseSelectorTestsTypesStaysManual)
{
    // The selector names a creature subtype the same line takes away: the affected set could change mid-layer.
    const EffectStaticSpec spec =
        parse(QStringLiteral("DB$ Effect | RememberObjects$ Targeted | StaticAbilities$ ST"),
              {{QStringLiteral("ST"),
                QStringLiteral("Mode$ Continuous | Affected$ Creature.Zombie+YouCtrl | SetPower$ 1 | SetToughness$ 1 | "
                               "AddType$ Warrior | RemoveCreatureTypes$ True")}});
    EXPECT_FALSE(spec.supported());
    EXPECT_TRUE(spec.reasons.contains(QStringLiteral("static:types"))) << joined(spec).toStdString();
}
