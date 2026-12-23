// SetState `Mode$ TurnFaceDown`: which forms the support check accepts.
#include <QFile>
#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

namespace
{

QStringList check(const char *line)
{
    const QMap<QString, QString> svars;
    return rules::checkAbilityLink(rules::ScriptAbility::parse(QString::fromLatin1(line)), false, &svars);
}

} // namespace

TEST(TurnFaceDownSpec, TheSourceOrATargetIsSupported)
{
    EXPECT_EQ(check("AB$ SetState | Cost$ 3 | Defined$ Self | Mode$ TurnFaceDown"), QStringList{});
    EXPECT_EQ(check("SP$ SetState | ValidTgts$ Creature.withMorph,Creature.withMegamorph | Mode$ TurnFaceDown"),
              QStringList{});
    EXPECT_EQ(check("SP$ SetState | ValidTgts$ Creature | Mode$ TurnFaceUp"), QStringList{});
    // #2775: every targeted permanent is turned over.
    EXPECT_EQ(check("DB$ SetState | ValidTgts$ Creature | TargetMin$ 0 | TargetMax$ 3 | Mode$ TurnFaceDown"),
              QStringList{});
}

TEST(TurnFaceDownSpec, FaceDownOptions)
{
    // The face-down default P/T and extra types are read while turning down (Cyber Conversion).
    EXPECT_EQ(check("DB$ SetState | Defined$ Self | Mode$ TurnFaceDown | FaceDownPower$ 2 | FaceDownToughness$ 2"),
              QStringList{});
    EXPECT_EQ(check("SP$ SetState | ValidTgts$ Creature | Mode$ TurnFaceDown | FaceDownSetType$ Artifact & Creature"),
              QStringList{});
    // Another P/T, a lone power, and a type list without Creature are not run by the server.
    EXPECT_TRUE(check("DB$ SetState | Defined$ Self | Mode$ TurnFaceDown | FaceDownPower$ 4 | FaceDownToughness$ 4")
                    .contains("param:SetState.FaceDownPower"));
    EXPECT_TRUE(check("DB$ SetState | Defined$ Self | Mode$ TurnFaceDown | FaceDownPower$ 2")
                    .contains("param:SetState.FaceDownPower"));
    EXPECT_TRUE(check("SP$ SetState | ValidTgts$ Creature | Mode$ TurnFaceDown | FaceDownSetType$ Artifact")
                    .contains("param:SetState.FaceDownSetType"));
    // Only turning face down reads them.
    EXPECT_TRUE(check("SP$ SetState | ValidTgts$ Creature | Mode$ TurnFaceUp | FaceDownPower$ 2 | "
                      "FaceDownToughness$ 2")
                    .contains("param:SetState.FaceDownPower"));
}

TEST(TurnFaceDownSpec, OtherFormsStayManual)
{
    EXPECT_TRUE(check("DB$ SetState | Defined$ Enchanted | Mode$ TurnFaceDown").contains("defined:Enchanted"));
    // An impossible pair of bounds, and one the server can't count.
    EXPECT_FALSE(
        check("DB$ SetState | ValidTgts$ Creature | TargetMin$ 3 | TargetMax$ 2 | Mode$ TurnFaceDown").isEmpty());
    EXPECT_FALSE(
        check("DB$ SetState | ValidTgts$ Creature | TargetMin$ 0 | TargetMax$ Nope | Mode$ TurnFaceDown").isEmpty());
    EXPECT_TRUE(check("SP$ SetState | ValidTgts$ Creature | Mode$ Unspecialize").contains("mode:Unspecialize"));
}

// The real scripts, when FORGE_CARDSFOLDER is set.
TEST(TurnFaceDownSpec, RealCards)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    if (folder.isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    struct Card
    {
        const char *file;
        bool handled;        ///< its SetState line is supported (other lines of the card may not be)
        bool sample = false; ///< every line of the card is supported
    };
    // Obscuring Aether is not a sample: its `ValidSpell$ Spell.isCastFaceDown` cost reduction is refused since #1078
    // (W23-1), on purpose. Before that the filter was ignored, which would have given every creature spell {1} less.
    for (const Card &card :
         {Card{"b/backslide", true, true}, Card{"m/master_of_the_veil", true, true},
          Card{"m/mischievous_quanar", true, true}, Card{"o/obscuring_aether", true},
          Card{"w/wall_of_deceit", true, true}, Card{"v/vesuvan_shapeshifter", true}, Card{"c/cyber_conversion", true},
          Card{"i/illithid_harvester_plant_tadpoles", false}, Card{"i/ixidron", false},
          Card{"m/mondassian_colony_ship", true}, Card{"w/weaver_of_lies", false}}) {
        QFile file(folder + "/" + card.file + ".txt");
        ASSERT_TRUE(file.open(QIODevice::ReadOnly)) << card.file;
        const rules::CardScript script = rules::CardScript::parse(QString::fromUtf8(file.readAll()));
        for (const rules::CardFace &face : script.faces) {
            if (card.sample) {
                const rules::FaceSupport support = rules::checkSupport(face);
                EXPECT_TRUE(support.vetoReasons.isEmpty())
                    << card.file << ": " << support.vetoReasons.join("; ").toStdString();
                for (const rules::AbilitySupport &ability : support.abilities) {
                    EXPECT_TRUE(ability.supported) << card.file << ": " << ability.reasons.join("; ").toStdString();
                }
            }
            QList<rules::ScriptAbility> lines = face.abilities;
            for (const QString &svar : face.svars) {
                lines.append(rules::ScriptAbility::parse(svar));
            }
            for (const rules::ScriptAbility &line : lines) {
                if (line.api == "SetState" && line.param("Mode") == "TurnFaceDown") {
                    const QStringList why = rules::checkAbilityLink(line, false, &face.svars);
                    EXPECT_EQ(why.isEmpty(), card.handled) << card.file << ": " << why.join("; ").toStdString();
                }
            }
        }
    }
}
