/** @file t5_effect_static_continuous_test.cpp
 *  @brief T5b Effect-hosted Continuous statics: the forms the server's own readers run (declares-combat, player
 *         protection, Set P/T, gated type grants, many statics) and the ones that stay manual. Made-up SVars.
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

QString pumpLine(int index)
{
    return QStringLiteral("Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1 | Description$ p%1").arg(index);
}
} // namespace

TEST(T5EffectStaticContinuous, DeclaresCombatIsSupported)
{
    // server_combat_restrictions.cpp declarationController reads an Effect's Declares* line.
    for (const char *line : {"Mode$ Continuous | Affected$ Player.Opponent | DeclaresBlockers$ You",
                             "Mode$ Continuous | Affected$ Player | DeclaresAttackers$ You",
                             "Mode$ Continuous | Affected$ Player.Other | DeclaresAttackers$ AttackingPlayer"}) {
        const EffectStaticSpec spec = parseOne(QString::fromLatin1(line));
        EXPECT_TRUE(spec.supported()) << line << ' ' << joined(spec).toStdString();
    }
    // A declarer nobody can be is refused.
    const EffectStaticSpec nobody =
        parseOne(QStringLiteral("Mode$ Continuous | Affected$ Player | DeclaresBlockers$ Someone"));
    EXPECT_FALSE(nobody.supported());
    EXPECT_TRUE(hasPrefix(nobody.reasons, QStringLiteral("static:combat"))) << joined(nobody).toStdString();
    // The declaration override has no face to measure a gate with, so a conditional declares stays manual.
    const EffectStaticSpec gated = parseOne(
        QStringLiteral("Mode$ Continuous | Affected$ Player | DeclaresBlockers$ You | IsPresent$ Creature.YouCtrl"));
    EXPECT_FALSE(gated.supported());
    EXPECT_TRUE(gated.reasons.contains(QStringLiteral("static:combat"))) << joined(gated).toStdString();
}

TEST(T5EffectStaticContinuous, PlayerKeywordStaticsAreSupported)
{
    // server_cant_target.cpp playerKeywordRefusal reads these from an Effect's statics.
    for (const char *keyword : {"Hexproof", "Shroud", "Protection:Card.Black:black", "Protection:Creature:creatures",
                                "Protection:Player.Opponent:opponents",
                                "Protection from everything"}) {
        const EffectStaticSpec spec =
            parseOne(QStringLiteral("Mode$ Continuous | Affected$ You | AddKeyword$ ") + QString::fromLatin1(keyword));
        EXPECT_TRUE(spec.supported()) << keyword << ' ' << joined(spec).toStdString();
    }
}

TEST(T5EffectStaticContinuous, ProtectionFormsThePlayerReaderCannotTakeStayManual)
{
    for (const char *keyword : {"Protection:Card.ChosenColor:chosen color"}) {
        const EffectStaticSpec spec =
            parseOne(QStringLiteral("Mode$ Continuous | Affected$ You | AddKeyword$ ") + QString::fromLatin1(keyword));
        EXPECT_FALSE(spec.supported()) << keyword;
        EXPECT_TRUE(hasPrefix(spec.reasons, QStringLiteral("static:keyword"))) << joined(spec).toStdString();
    }
}

TEST(T5EffectStaticContinuous, KeywordsWithNoEffectReaderStayManual)
{
    // EffectStaticSpec refuses UntapAdjust and CantSearchLibrary on an Effect's line (the search restriction is read
    // elsewhere); Piracy has no server reader at all.
    for (const char *keyword : {"UntapAdjust:Permanent:2", "Piracy", "CantSearchLibrary"}) {
        const EffectStaticSpec spec =
            parseOne(QStringLiteral("Mode$ Continuous | Affected$ You | AddKeyword$ ") + QString::fromLatin1(keyword));
        EXPECT_FALSE(spec.supported()) << keyword;
        EXPECT_TRUE(hasPrefix(spec.reasons, QStringLiteral("static:keyword"))) << joined(spec).toStdString();
    }
}

TEST(T5EffectStaticContinuous, SetPtFromAnEffectIsSupported)
{
    // server_pt_statics.cpp applies Set (layer 7b) from an Effect's statics like Additive.
    const EffectStaticSpec spec =
        parseOne(QStringLiteral("Mode$ Continuous | Affected$ Creature.YouCtrl | SetPower$ 3 | SetToughness$ 3"));
    EXPECT_TRUE(spec.supported()) << joined(spec).toStdString();
}

TEST(T5EffectStaticContinuous, CharacteristicDefiningPtOnAnEffectStaysManual)
{
    // A defining static defines its own card, not the Effect, so the server skips it for an Effect source.
    const QMap<QString, QString> svars{
        {"ST", "Mode$ Continuous | CharacteristicDefining$ True | SetPower$ X | SetToughness$ X"},
        {"X", "Count$Valid Land.YouCtrl"}};
    const EffectStaticSpec spec = parse(QStringLiteral("DB$ Effect | StaticAbilities$ ST"), svars);
    EXPECT_FALSE(spec.supported());
    EXPECT_TRUE(spec.reasons.contains(QStringLiteral("static:pt"))) << joined(spec).toStdString();
}

TEST(T5EffectStaticContinuous, ConditionalTypeGrantIsRead)
{
    // server_rules_support.cpp measures the grant's gate when it applies the types.
    const EffectStaticSpec gated =
        parse(QStringLiteral("DB$ Effect | RememberObjects$ Self | StaticAbilities$ ST"),
              {{"ST", "Mode$ Continuous | Affected$ Card.IsRemembered | AddType$ Island | IsPresent$ Land"}});
    EXPECT_TRUE(gated.supported()) << joined(gated).toStdString();
    // RemoveLandTypes$ rides along with AddType$ (Cyclopean Tomb's Swamp).
    const EffectStaticSpec swamp =
        parse(QStringLiteral("DB$ Effect | RememberObjects$ Self | StaticAbilities$ ST"),
              {{"ST", "Mode$ Continuous | Affected$ Card.IsRemembered | AddType$ Swamp | RemoveLandTypes$ True"}});
    EXPECT_TRUE(swamp.supported()) << joined(swamp).toStdString();
}

TEST(T5EffectStaticContinuous, TypeGrantOnAffectedDefinedStaysManual)
{
    // The server refuses AffectedDefined for an Effect's type grant.
    const EffectStaticSpec spec =
        parseOne(QStringLiteral("Mode$ Continuous | AffectedDefined$ Enchanted | AddType$ Island"));
    EXPECT_FALSE(spec.supported());
    EXPECT_TRUE(spec.reasons.contains(QStringLiteral("static:types"))) << joined(spec).toStdString();
}

TEST(T5EffectStaticContinuous, ManyStaticsAreSupportedUpToTheCap)
{
    QMap<QString, QString> nine;
    QStringList names;
    for (int i = 0; i < 9; ++i) {
        const QString name = QStringLiteral("S%1").arg(i);
        nine.insert(name, pumpLine(i));
        names.append(name);
    }
    const EffectStaticSpec many =
        parse(QStringLiteral("DB$ Effect | StaticAbilities$ ") + names.join(QLatin1Char(',')), nine);
    EXPECT_TRUE(many.supported()) << joined(many).toStdString();
    EXPECT_EQ(many.statics.size(), 9);

    QMap<QString, QString> tooMany;
    QStringList tooManyNames;
    for (int i = 0; i < 33; ++i) {
        const QString name = QStringLiteral("S%1").arg(i);
        tooMany.insert(name, pumpLine(i));
        tooManyNames.append(name);
    }
    const EffectStaticSpec over =
        parse(QStringLiteral("DB$ Effect | StaticAbilities$ ") + tooManyNames.join(QLatin1Char(',')), tooMany);
    EXPECT_FALSE(over.supported());
    EXPECT_TRUE(over.reasons.contains(QStringLiteral("static:count"))) << joined(over).toStdString();
}

TEST(T5EffectStaticContinuous, AStaticReadingRememberedWithoutAProducerStaysManual)
{
    const QMap<QString, QString> svars{{"ST", "Mode$ Continuous | Affected$ Card.IsRemembered | AddPower$ 1"}};
    const EffectStaticSpec none = parse(QStringLiteral("DB$ Effect | StaticAbilities$ ST"), svars);
    EXPECT_FALSE(none.supported());
    EXPECT_TRUE(none.reasons.contains(QStringLiteral("static:remembered"))) << joined(none).toStdString();
    // A link that keeps the set (or reads the chain's own) can run it.
    for (const char *remember : {"Self", "Remembered", "Targeted"}) {
        const EffectStaticSpec kept =
            parse(QStringLiteral("DB$ Effect | RememberObjects$ ") + QString::fromLatin1(remember) +
                      QStringLiteral(" | StaticAbilities$ ST"),
                  svars);
        EXPECT_TRUE(kept.supported()) << remember << ' ' << joined(kept).toStdString();
    }
}

TEST(T5EffectStaticContinuous, StackKeywordGrantsKeepWhatTheStackReadersRun)
{
    const EffectStaticSpec convoke = parseOne(
        QStringLiteral("Mode$ Continuous | Affected$ Card.YouCtrl | AffectedZone$ Stack | AddKeyword$ Convoke"));
    EXPECT_TRUE(convoke.supported()) << joined(convoke).toStdString();
    // A card selector the server can't judge keeps the stack grant manual.
    const EffectStaticSpec unreadable = parseOne(
        QStringLiteral("Mode$ Continuous | Affected$ Card.nonPurple | AffectedZone$ Stack | AddKeyword$ Convoke"));
    EXPECT_FALSE(unreadable.supported());
    EXPECT_TRUE(hasPrefix(unreadable.reasons, QStringLiteral("static:zone-keyword")))
        << joined(unreadable).toStdString();
}

TEST(T5EffectStaticContinuous, RemoveAllAbilitiesFromAnEffectIsSupported)
{
    // server_lost_abilities.cpp reads an Effect's `RemoveAllAbilities$` static.
    const EffectStaticSpec spec =
        parse(QStringLiteral("DB$ Effect | RememberObjects$ Self | StaticAbilities$ ST"),
              {{"ST", "Mode$ Continuous | Affected$ Card.IsRemembered | RemoveAllAbilities$ True | "
                      "AffectedZone$ Battlefield"}});
    EXPECT_TRUE(spec.supported()) << joined(spec).toStdString();
}

TEST(T5EffectStaticContinuous, RemoveAllAbilitiesTheServerCannotReadStaysManual)
{
    // #2151 reads a supported combat restriction beside the removal (Immovable Rod); a hidden keyword the combat
    // reader does not know is still not read with it, so that line stays manual.
    const EffectStaticSpec immovable = parse(
        QStringLiteral("DB$ Effect | RememberObjects$ Self | StaticAbilities$ ST"),
        {{"ST", "Mode$ Continuous | Affected$ Card.IsRemembered | AddHiddenKeyword$ CARDNAME can't attack or block. | "
                "RemoveAllAbilities$ True"}});
    EXPECT_TRUE(immovable.supported()) << joined(immovable).toStdString();
    const EffectStaticSpec rod = parse(
        QStringLiteral("DB$ Effect | RememberObjects$ Self | StaticAbilities$ ST"),
        {{"ST", "Mode$ Continuous | Affected$ Card.IsRemembered | AddHiddenKeyword$ CARDNAME doesn't untap during "
                "your untap step. | RemoveAllAbilities$ True"}});
    EXPECT_FALSE(rod.supported());
    EXPECT_TRUE(hasPrefix(rod.reasons, QStringLiteral("static:lose-abilities"))) << joined(rod).toStdString();
    // A removal reading a remembered set the link never kept is refused as remembered.
    const EffectStaticSpec unkept =
        parse(QStringLiteral("DB$ Effect | StaticAbilities$ ST"),
              {{"ST", "Mode$ Continuous | Affected$ Card.IsRemembered | RemoveAllAbilities$ True"}});
    EXPECT_FALSE(unkept.supported());
    EXPECT_TRUE(unkept.reasons.contains(QStringLiteral("static:remembered"))) << joined(unkept).toStdString();
}

TEST(T5EffectStaticContinuous, AContinuousLineWithNothingToRunIsANoOp)
{
    // Only descriptive keys: there is nothing for the server to apply, so the line is carried as a no-op.
    const EffectStaticSpec spec =
        parseOne(QStringLiteral("Mode$ Continuous | Affected$ You | Description$ You get 20% cooler."));
    EXPECT_TRUE(spec.supported()) << joined(spec).toStdString();
    // An unknown key is never a no-op.
    const EffectStaticSpec unknown = parseOne(QStringLiteral("Mode$ Continuous | Affected$ You | ControlVote$ True"));
    EXPECT_FALSE(unknown.supported());
    EXPECT_TRUE(unknown.reasons.contains(QStringLiteral("static:mode.Continuous"))) << joined(unknown).toStdString();
}

TEST(T5EffectStaticContinuous, ContinuousWithNoServerConsumerStaysManual)
{
    // GainControl from an Effect's static is not read by server_control_statics.cpp.
    const EffectStaticSpec spec =
        parseOne(QStringLiteral("Mode$ Continuous | Affected$ Creature.YouCtrl | GainControl$ You"));
    EXPECT_FALSE(spec.supported());
    EXPECT_TRUE(spec.reasons.contains(QStringLiteral("static:mode.Continuous"))) << joined(spec).toStdString();
}
