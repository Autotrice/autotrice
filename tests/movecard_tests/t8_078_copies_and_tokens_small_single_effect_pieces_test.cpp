/** @file t8_078_copies_and_tokens_small_single_effect_pieces_test.cpp
 *  @brief TRAIN-T8-078: small single-effect pieces on Token / Clone / CopyPermanent.
 *  @ingroup Tests
 */

#include <QFile>
#include <QString>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

namespace
{
QString readCard(const char *path)
{
    QFile f(QStringLiteral("C:/Users/Dan/projects/forge-cards/forge-gui/res/cardsfolder/") + QLatin1String(path));
    if (!f.open(QIODevice::ReadOnly)) {
        return {};
    }
    return QString::fromUtf8(f.readAll());
}
} // namespace

TEST(T8078Probe, Probe)
{
    for (const char *p : {"b/brimaz_king_of_oreskos.txt", "c/cephalid_facetaker.txt", "p/purphoross_intervention.txt",
                          "u/urabrasks_forge.txt", "c/corpseweft.txt", "i/inscription_of_insight.txt",
                          "k/kresh_the_bloodbraided_avatar.txt", "m/misty_salon.txt",
                          "r/rootha_mastering_the_moment.txt"}) {
        const rules::CardScript script = rules::CardScript::parse(readCard(p));
        for (const auto &face : script.faces) {
            const rules::FaceSupport s = rules::checkSupport(face);
            for (const auto &a : s.abilities) {
                if (!a.supported) {
                    std::cout << "Failure PROBE " << p << " " << a.source.toStdString() << " " << a.api.toStdString() << " "
                                  << a.reasons.join(',').toStdString() << "\n";
                }
            }
        }
    }
    ADD_FAILURE();
}
