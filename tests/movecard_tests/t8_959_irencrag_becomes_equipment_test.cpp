/** @file t8_959_irencrag_becomes_equipment_test.cpp
 *  @brief t8-959: The Irencrag stays manual. Its Animate grants `Equip:3` plus an Equipped +N/+N static, but the
 *         server cannot activate an Equip granted by a buff (Equip activation reads only the printed face, and the
 *         card has lost all abilities), so supporting the card would leave the Equipment unable to equip.
 *  @ingroup Tests
 */

#include <QFile>
#include <QString>
#include <cstdlib>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/animate_spec.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{
const char *kPump = "Mode$ Continuous | AffectedDefined$ Equipped | Affected$ Creature | AddPower$ 3 | AddToughness$ 3";
}

TEST(T8959Irencrag, AnimateGrantingEquipAndAnEquippedPumpIsRefused)
{
    const QMap<QString, QString> svars = {{"EquipPump", QString::fromLatin1(kPump)}};
    const rules::AnimateSpec spec = rules::AnimateSpec::parse(
        rules::ScriptAbility::parse(QStringLiteral(
            "DB$ Animate | RemoveAllAbilities$ True | Keywords$ Equip:3 | staticAbilities$ EquipPump | Defined$ Self | "
            "Name$ Blade | Types$ Legendary,Artifact,Equipment | Duration$ Permanent | Optional$ True")),
        svars);
    EXPECT_FALSE(spec.unsupported.isEmpty()) << "a buff-granted Equip cannot be activated, so this stays manual";
}

TEST(T8959Irencrag, TheRealCardIsStillReportedAsNotAutomated)
{
    const char *forge = std::getenv("FORGE_CARDSFOLDER");
    if (!forge) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER is not set";
    }
    QFile real(QString::fromUtf8(forge) + QStringLiteral("/t/the_irencrag.txt"));
    ASSERT_TRUE(real.open(QIODevice::ReadOnly | QIODevice::Text)) << real.fileName().toStdString();
    rules::CardScriptLibrary library;
    library.addScript(QStringLiteral("the_irencrag"), QString::fromUtf8(real.readAll()));
    const auto lookup = library.find(QStringLiteral("The Irencrag"));
    ASSERT_TRUE(lookup);
    const rules::FaceSupport support = rules::checkSupport(lookup.script->faces[lookup.face]);
    bool anyUnsupported = false;
    for (const rules::AbilitySupport &ability : support.abilities) {
        anyUnsupported = anyUnsupported || !ability.supported;
    }
    EXPECT_TRUE(anyUnsupported);
}
