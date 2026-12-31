// Uses real Forge scripts read at runtime from FORGE_CARDSFOLDER (not copied); skips when unset.

#include <QDir>
#include <QFile>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/commander_pairing.h>

using namespace rules;

namespace
{

// Forge file layout: <first letter>/<name_with_underscores>.txt
bool load(const char *file, CardFace &out)
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    QFile f(QDir(folder).filePath(QString::fromLatin1(file)));
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return false;
    }
    const CardScript s = CardScript::parse(QString::fromUtf8(f.readAll()));
    if (s.faces.isEmpty()) {
        return false;
    }
    out = s.faces.first();
    return true;
}

#define LOAD2(A, B)                                                                                                    \
    if (qEnvironmentVariable("FORGE_CARDSFOLDER").isEmpty())                                                           \
        GTEST_SKIP() << "set FORGE_CARDSFOLDER";                                                                       \
    CardFace a, b;                                                                                                     \
    ASSERT_TRUE(load(A, a)) << A;                                                                                      \
    ASSERT_TRUE(load(B, b)) << B

} // namespace

TEST(CommanderPairing, PlainPartner)
{
    LOAD2("t/tymna_the_weaver.txt", "a/alisaie_leveilleur.txt");
    // Tymna has plain Partner; Alisaie has Partner with, so that is not a pair.
    EXPECT_FALSE(checkCommanderPair(a, b).ok);
    CardFace c;
    ASSERT_TRUE(load("k/kraum_ludevics_opus.txt", c));
    EXPECT_TRUE(checkCommanderPair(a, c).ok);
    EXPECT_EQ(checkCommanderPair(c, a).rule, QStringLiteral("Partner"));
}

TEST(CommanderPairing, PartnerWith)
{
    LOAD2("a/alisaie_leveilleur.txt", "a/alphinaud_leveilleur.txt");
    EXPECT_TRUE(checkCommanderPair(a, b).ok);
    EXPECT_TRUE(checkCommanderPair(b, a).ok);
    EXPECT_EQ(checkCommanderPair(a, b).rule, QStringLiteral("Partner with"));
    CardFace tymna;
    ASSERT_TRUE(load("t/tymna_the_weaver.txt", tymna));
    const CommanderPairResult r = checkCommanderPair(a, tymna);
    EXPECT_FALSE(r.ok);
    EXPECT_TRUE(r.reason.contains(QStringLiteral("Alphinaud Leveilleur"))) << r.reason.toStdString();
}

TEST(CommanderPairing, PartnerWithShortName)
{
    // `K:Partner with:Rory Williams:Rory` carries a short name after the full one.
    LOAD2("a/amy_pond.txt", "r/rory_williams.txt");
    EXPECT_TRUE(checkCommanderPair(a, b).ok);
}

TEST(CommanderPairing, FriendsForever)
{
    LOAD2("c/chief_jim_hopper.txt", "d/dustin_gadget_genius.txt");
    const CommanderPairResult r = checkCommanderPair(a, b);
    EXPECT_TRUE(r.ok) << r.reason.toStdString();
    EXPECT_EQ(r.rule, QStringLiteral("Friends forever"));
    CardFace tymna;
    ASSERT_TRUE(load("t/tymna_the_weaver.txt", tymna));
    EXPECT_FALSE(checkCommanderPair(a, tymna).ok);
}

TEST(CommanderPairing, Background)
{
    LOAD2("a/alora_merry_thief.txt", "a/acolyte_of_bahamut.txt");
    EXPECT_TRUE(checkCommanderPair(a, b).ok);
    EXPECT_TRUE(checkCommanderPair(b, a).ok);
    EXPECT_EQ(checkCommanderPair(a, b).rule, QStringLiteral("Background"));
    // Two Backgrounds, or Choose a Background with an ordinary creature, do not pair.
    EXPECT_FALSE(checkCommanderPair(b, b).ok);
    CardFace tymna;
    ASSERT_TRUE(load("t/tymna_the_weaver.txt", tymna));
    const CommanderPairResult r = checkCommanderPair(a, tymna);
    EXPECT_FALSE(r.ok);
    EXPECT_TRUE(r.reason.contains(QStringLiteral("Background")));
}

TEST(CommanderPairing, DoctorsCompanion)
{
    LOAD2("a/ace_fearless_rebel.txt", "t/the_eleventh_doctor.txt");
    EXPECT_TRUE(checkCommanderPair(a, b).ok);
    EXPECT_TRUE(checkCommanderPair(b, a).ok);
    EXPECT_EQ(checkCommanderPair(a, b).rule, QStringLiteral("Doctor's companion"));
    CardFace other;
    ASSERT_TRUE(load("a/adric_mathematical_genius.txt", other));
    const CommanderPairResult r = checkCommanderPair(a, other);
    EXPECT_FALSE(r.ok);
    EXPECT_TRUE(r.reason.contains(QStringLiteral("Time Lord Doctor")));
}

TEST(CommanderPairing, NoAbilities)
{
    LOAD2("t/tymna_the_weaver.txt", "a/ace_fearless_rebel.txt");
    EXPECT_FALSE(checkCommanderPair(a, b).ok);
    CardFace plain;
    plain.name = QStringLiteral("Bear");
    plain.types = QStringLiteral("Creature Bear");
    CardFace plain2 = plain;
    const CommanderPairResult r = checkCommanderPair(plain, plain2);
    EXPECT_FALSE(r.ok);
    EXPECT_FALSE(r.reason.isEmpty());
}
