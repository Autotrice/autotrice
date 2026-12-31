/** @file t8_828_copy_permanent_and_clone_keys_test.cpp
 *  @brief T8-828: a CopyPermanent whose source is a random pick from the card pool (`ValidSupportedCopy$` with
 *         `RandomCopied$ True`) names its source and so raises no `defined:CopyPermanent.` reason. Made-up scripts.
 *  @ingroup Tests
 */

#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

QStringList reasonsOfText(const char *text)
{
    const rules::CardScript script = rules::CardScript::parse(QString::fromUtf8(text));
    QStringList out;
    for (const rules::CardFace &face : script.faces) {
        const rules::FaceSupport support = rules::checkSupport(face);
        for (const rules::AbilitySupport &a : support.abilities) {
            out += a.reasons;
        }
        out += support.vetoReasons;
    }
    out.removeDuplicates();
    return out;
}

} // namespace

TEST(T8828CopyPermanentKeys, RandomPoolCopyOnAnActivatedAbilityNamesItsSource)
{
    const QStringList reasons = reasonsOfText("Name:Test Pool\nManaCost:1 G\nTypes:Artifact\n"
                                              "A:AB$ CopyPermanent | Cost$ X T Discard<1/Card> | "
                                              "ValidSupportedCopy$ Creature.cmcEQX | RandomCopied$ True | "
                                              "RandomNum$ 1 | SorcerySpeed$ True\n"
                                              "SVar:X:Count$xPaid\n");
    EXPECT_FALSE(reasons.contains(QStringLiteral("defined:CopyPermanent."))) << reasons.join(',').toStdString();
}

TEST(T8828CopyPermanentKeys, ARandomPoolCopyWithNoSelectorStillNamesNoSource)
{
    const QStringList reasons = reasonsOfText("Name:Test Pool\nManaCost:1 G\nTypes:Artifact\n"
                                              "A:AB$ CopyPermanent | Cost$ T\n");
    EXPECT_FALSE(reasons.isEmpty());
}

TEST(T8828CopyPermanentKeys, ARandomPoolPickWithoutRandomStaysRefused)
{
    const QStringList reasons = reasonsOfText("Name:Test Pool\nManaCost:1 G\nTypes:Artifact\n"
                                              "A:AB$ CopyPermanent | Cost$ X T | ValidSupportedCopy$ Creature.cmcEQX\n"
                                              "SVar:X:Count$xPaid\n");
    EXPECT_TRUE(reasons.contains(QStringLiteral("param:CopyPermanent.ValidSupportedCopy")));
}
