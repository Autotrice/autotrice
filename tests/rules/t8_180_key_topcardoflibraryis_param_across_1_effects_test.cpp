// T8-180 KEY-TOPCARDOFLIBRARYIS-PARAM-ACROSS-1-EFFECTS: `TopCardOfLibraryIs$` read by every Continuous reader (keyword,
// P/T, ability grant, gains-abilities), one case per value form the coverage dump named. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/ability_grant.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const QString &staticLine, const QString &svars = QString())
{
    const QString script = QStringLiteral("Name:Test Top\nManaCost:1 G\nTypes:Creature Elf\nPT:2/2\n") + staticLine +
                           QLatin1Char('\n') + svars;
    const FaceSupport support = checkSupport(CardScript::parse(script).faces[0]);
    QStringList all;
    for (const AbilitySupport &a : support.abilities) {
        all.append(a.reasons);
    }
    return all;
}

bool topCardRaised(const QStringList &reasons)
{
    for (const QString &r : reasons) {
        if (r.contains(QLatin1String("TopCardOfLibraryIs"))) {
            return true;
        }
    }
    return false;
}
} // namespace

TEST(T8_180TopCardOfLibraryIs, AddAbilityGatedByLand)
{
    const QStringList r = reasonsOf(
        QStringLiteral("S:Mode$ Continuous | AffectedDefined$ Self | AddAbility$ AnyMana | TopCardOfLibraryIs$ Land"),
        QStringLiteral("SVar:AnyMana:AB$ Mana | Cost$ T | Produced$ Any | Amount$ 2\n"));
    EXPECT_FALSE(topCardRaised(r)) << r.join(QLatin1String(", ")).toStdString();
}

TEST(T8_180TopCardOfLibraryIs, PumpGatedByCreature)
{
    const QStringList r =
        reasonsOf(QStringLiteral("S:Mode$ Continuous | AffectedDefined$ Self | AddPower$ 3 | AddToughness$ 3 | "
                                 "TopCardOfLibraryIs$ Creature"));
    EXPECT_FALSE(topCardRaised(r)) << r.join(QLatin1String(", ")).toStdString();
}

TEST(T8_180TopCardOfLibraryIs, GainsAbilitiesGatedByGoblinAndCreatureArtifact)
{
    for (const char *value : {"Goblin", "Creature,Artifact"}) {
        const QStringList r =
            reasonsOf(QStringLiteral("S:Mode$ Continuous | AffectedDefined$ Self | EffectZone$ Battlefield | "
                                     "GainsAbilitiesOf$ Goblin.TopLibrary+YouCtrl | TopCardOfLibraryIs$ %1 | "
                                     "GainsAbilitiesOfZones$ Library")
                          .arg(QString::fromLatin1(value)));
        EXPECT_FALSE(topCardRaised(r)) << value << ": " << r.join(QLatin1String(", ")).toStdString();
    }
}

TEST(T8_180TopCardOfLibraryIs, KeywordGrantGated)
{
    const QStringList r = reasonsOf(
        QStringLiteral("S:Mode$ Continuous | AffectedDefined$ Self | AddKeyword$ Flying | TopCardOfLibraryIs$ Land"));
    EXPECT_FALSE(topCardRaised(r)) << r.join(QLatin1String(", ")).toStdString();
}

TEST(T8_180TopCardOfLibraryIs, AbilityGrantReadsTheGate)
{
    const CardFace face =
        CardScript::parse(
            QStringLiteral(
                "Name:Test Top\nManaCost:1 G\nTypes:Creature Elf\nPT:2/2\n"
                "S:Mode$ Continuous | AffectedDefined$ Self | AddAbility$ AnyMana | TopCardOfLibraryIs$ Land\n"
                "SVar:AnyMana:AB$ Mana | Cost$ T | Produced$ Any | Amount$ 2\n"))
            .faces[0];
    const AbilityGrant grant = AbilityGrant::parse(face.statics[0], face);
    EXPECT_TRUE(grant.hasTopCard);
    EXPECT_TRUE(grant.supported()) << grant.unsupported.join(QLatin1String(", ")).toStdString();
    const AbilityGrant bad = AbilityGrant::parse(
        ScriptAbility::parse(QStringLiteral("Mode$ Continuous | AffectedDefined$ Self | AddAbility$ AnyMana | "
                                            "TopCardOfLibraryIs$ Creature.cmcEQX")),
        face);
    EXPECT_FALSE(bad.supported());
}

TEST(T8_180TopCardOfLibraryIs, GrantedStaticsAndReplacementsRefuseTheGate)
{
    for (const char *param : {"AddStaticAbility$ St", "AddReplacementEffect$ Rep", "AddReplacementEffects$ Rep"}) {
        const CardFace face =
            CardScript::parse(QStringLiteral("Name:Test Top\nManaCost:1 G\nTypes:Creature Elf\nPT:2/2\n"
                                             "S:Mode$ Continuous | AffectedDefined$ Self | %1 | "
                                             "TopCardOfLibraryIs$ Land\n"
                                             "SVar:St:Mode$ Continuous | Affected$ Card.Self | AddKeyword$ Flying\n"
                                             "SVar:Rep:Event$ Moved | ValidCard$ Card.Self | Destination$ Graveyard | "
                                             "ReplaceWith$ Exile\n")
                                  .arg(QString::fromLatin1(param)))
                .faces[0];
        const AbilityGrant grant = AbilityGrant::parse(face.statics[0], face);
        EXPECT_FALSE(grant.supported()) << param;
        EXPECT_TRUE(topCardRaised(grant.unsupported)) << param;
    }
}
