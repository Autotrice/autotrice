/**
 *  @file derived_face_cache_test.cpp
 *  @brief #4651: the faces the server builds from a script's faces (bestowed, fused, merged, prototype, granted
 * ability, stripped, exchanged text box) go when their library does, and read the same as before while it lives.
 * #4676: they also follow an edit of the face they were built from.
 */

#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_rules_support.h"

#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/zone_names.h>
#include <memory>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

const QString kEidolon =
    QStringLiteral("Name:Test Eidolon\nManaCost:1 B\nTypes:Enchantment Creature Spirit\nPT:1/1\nK:Bestow:4 B\n");
const QString kFireIce = QStringLiteral("Name:Test Fire\nManaCost:R\nTypes:Sorcery\nK:Fuse\n"
                                        "A:SP$ GainLife | Defined$ You | LifeAmount$ 3 | SpellDescription$ gain 3.\n"
                                        "AlternateMode:Split\n\nALTERNATE\n\n"
                                        "Name:Test Ice\nManaCost:B\nTypes:Sorcery\n"
                                        "A:SP$ GainLife | Defined$ You | LifeAmount$ 5 | SpellDescription$ gain 5.\n");
const QString kProxy =
    QStringLiteral("Name:Test Proxy\nManaCost:7\nTypes:Artifact Creature Construct\nPT:4/3\nK:Prototype:1 U U:2:1\n");

const QString kVar = QStringLiteral("X");

rules::CardFace faceOf(const QString &name, const QString &amount)
{
    const QString text = QStringLiteral("Name:%1\nManaCost:5\nTypes:Creature Bear\nPT:4/4\nK:Prototype:2 U:1:1\n"
                                        "A:AB$ Draw | Cost$ T | NumCards$ X\nSVar:X:Number$%2\n")
                             .arg(name, amount);
    return rules::CardScript::parse(text).faces[0];
}

/// CR 702.103b, 702.102a: the Aura face of a bestowed card and the fused face of a split card are built from the
/// card's script, and used to keep that script for the life of the thread. They now let it go with its library.
TEST(DerivedFaceCacheTest, ABestowedOrFusedFaceDoesNotKeepItsScript)
{
    Server_CardZone table(nullptr, ZoneNames::TABLE, true, ServerInfo_Zone::PublicZone);
    Server_Card eidolon({"Test Eidolon", ""}, 1, 0, 0);
    eidolon.setZone(&table);
    eidolon.setCastMode(CastMode::Bestow);
    std::weak_ptr<const rules::CardScript> bestowSource;
    std::weak_ptr<const rules::CardScript> fuseSource;
    {
        rules::CardScriptLibrary library;
        library.addScript("eidolon", kEidolon);
        library.addScript("fire", kFireIce);
        const rules::CardFace *aura = serverrules::printedFaceOf(library, &eidolon);
        ASSERT_TRUE(aura);
        EXPECT_TRUE(aura->types.contains(QStringLiteral("Aura"))) << aura->types.toStdString();
        EXPECT_FALSE(aura->types.contains(QStringLiteral("Creature"))) << aura->types.toStdString();
        const auto fire = library.find(QStringLiteral("Test Fire"));
        ASSERT_TRUE(fire);
        const std::shared_ptr<const rules::CardScript> fused = serverrules::fusedScriptOf(fire.script);
        ASSERT_TRUE(fused);
        bestowSource = library.find(QStringLiteral("Test Eidolon")).script;
        fuseSource = fire.script;
    }
    EXPECT_TRUE(bestowSource.expired()) << "the bestowed face's cache kept its script";
    EXPECT_TRUE(fuseSource.expired()) << "the fused face's cache kept its script";

    // A new library's script, whatever address it gets, gives its own Aura face (CR 702.103b).
    rules::CardScriptLibrary again;
    again.addScript("eidolon", QString(kEidolon).replace(QStringLiteral("PT:1/1"), QStringLiteral("PT:3/3")));
    const rules::CardFace *aura = serverrules::printedFaceOf(again, &eidolon);
    ASSERT_TRUE(aura);
    EXPECT_EQ(aura->pt, QStringLiteral("3/3"));
    eidolon.setZone(nullptr);
}

/// CR 718.3b, 707.9a: a prototyped card's face and a copy's face with an ability added are built per library face. They
/// are kept while their library lives (the same pointer on a second read) and dropped once it is gone.
TEST(DerivedFaceCacheTest, PrototypeAndGrantedFacesGoWithTheirLibrary)
{
    const std::size_t before = serverrules::derivedFaceCountForTest();
    Server_Card proxy({"Test Proxy", ""}, 1, 0, 0);
    proxy.setCastMode(CastMode::Prototype);
    Server_Card copy({"Test Copy", ""}, 2, 0, 0);
    copy.setCopyOf(QStringLiteral("Test Proxy"));
    CardRulesState::CopyMods mods = copy.getCopyMods();
    mods.grantedAbility = QStringLiteral("AB$ Draw | Cost$ T | NumCards$ 1 | SpellDescription$ Draw a card.");
    copy.setCopyMods(mods);
    {
        rules::CardScriptLibrary library;
        library.addScript("proxy", kProxy);
        const rules::CardFace *prototype = serverrules::printedFaceOf(library, &proxy);
        ASSERT_TRUE(prototype);
        EXPECT_EQ(prototype->pt, QStringLiteral("2/1"));
        EXPECT_EQ(prototype->manaCost, QStringLiteral("1 U U"));
        EXPECT_EQ(serverrules::printedFaceOf(library, &proxy), prototype) << "a second read builds it again";
        const rules::CardFace *granted = serverrules::printedFaceOf(library, &copy);
        ASSERT_TRUE(granted);
        EXPECT_EQ(granted->pt, QStringLiteral("4/3"));
        EXPECT_EQ(granted->abilities.size(), 1);
        EXPECT_EQ(serverrules::derivedFaceCountForTest(), before + 2);
    }
    EXPECT_EQ(serverrules::derivedFaceCountForTest(), before) << "the library's faces outlived it";
}

/// #4651: two different faces read through one address (a freed face's address can be handed to another) each keep
/// their own prototype face: reading one does not evict the other, and each pointer handed out stays correct.
TEST(DerivedFaceCacheTest, AlternatingFacesKeepBothPrototypeFaces)
{
    rules::CardScriptLibrary library;
    library.addScript("proxy", kProxy);
    library.addScript("other",
                      QString(kProxy)
                          .replace(QStringLiteral("Test Proxy"), QStringLiteral("Test Other Proxy"))
                          .replace(QStringLiteral("K:Prototype:1 U U:2:1"), QStringLiteral("K:Prototype:2 G:3:2")));
    const auto proxy = library.find(QStringLiteral("Test Proxy"));
    const auto other = library.find(QStringLiteral("Test Other Proxy"));
    ASSERT_TRUE(proxy);
    ASSERT_TRUE(other);
    const std::size_t before = serverrules::derivedFaceCountForTest();

    rules::CardFace face = proxy.script->faces[0];
    const rules::CardFace *first = serverrules::prototypeFaceForTest(library, &face);
    face = other.script->faces[0];
    const rules::CardFace *second = serverrules::prototypeFaceForTest(library, &face);
    ASSERT_NE(first, second);
    for (int round = 0; round < 2; ++round) {
        face = proxy.script->faces[0];
        EXPECT_EQ(serverrules::prototypeFaceForTest(library, &face), first) << "built again";
        EXPECT_EQ(first->pt, QStringLiteral("2/1"));
        EXPECT_EQ(first->manaCost, QStringLiteral("1 U U"));
        face = other.script->faces[0];
        EXPECT_EQ(serverrules::prototypeFaceForTest(library, &face), second) << "built again";
        EXPECT_EQ(second->pt, QStringLiteral("3/2"));
        EXPECT_EQ(second->manaCost, QStringLiteral("2 G"));
    }
    EXPECT_EQ(serverrules::derivedFaceCountForTest(), before + 2);
}

/// #4676: the stripped and exchanged faces follow any edit of a source face and rebuild in place, so a pointer handed
/// out earlier reads the fresh face.
TEST(DerivedFaceCacheTest, StrippedFaceFollowsAnSVarValueAndSpecializeColor)
{
    const rules::CardScriptLibrary library;
    rules::CardFace printed = faceOf(QStringLiteral("Stripped 4676"), QStringLiteral("1"));
    const rules::CardFace *stripped = serverrules::strippedFaceForTest(library, &printed);
    ASSERT_EQ(stripped->svars.value(kVar), QStringLiteral("Number$1"));
    ASSERT_TRUE(stripped->abilities.isEmpty());

    printed.svars[kVar] = QStringLiteral("Number$2");
    ASSERT_EQ(serverrules::strippedFaceForTest(library, &printed), stripped) << "rebuilt in place";
    EXPECT_EQ(stripped->svars.value(kVar), QStringLiteral("Number$2"));

    printed.specializeColor = QStringLiteral("BLUE");
    ASSERT_EQ(serverrules::strippedFaceForTest(library, &printed), stripped);
    EXPECT_EQ(stripped->specializeColor, QStringLiteral("BLUE"));
}

TEST(DerivedFaceCacheTest, ExchangedFaceFollowsAReceivedSVarValue)
{
    const rules::CardScriptLibrary library;
    rules::CardFace own = faceOf(QStringLiteral("Own 4676"), QStringLiteral("1"));
    own.svars.clear();
    rules::CardFace received = faceOf(QStringLiteral("Received 4676"), QStringLiteral("1"));
    const rules::CardFace *exchanged = serverrules::exchangedFaceForTest(library, &own, &received);
    ASSERT_EQ(exchanged->svars.value(kVar), QStringLiteral("Number$1"));

    received.svars[kVar] = QStringLiteral("Number$2");
    ASSERT_EQ(received.svars.size(), 1) << "the count stays the same";
    ASSERT_EQ(serverrules::exchangedFaceForTest(library, &own, &received), exchanged) << "rebuilt in place";
    EXPECT_EQ(exchanged->svars.value(kVar), QStringLiteral("Number$2"));
}

TEST(DerivedFaceCacheTest, ExchangedFaceFollowsOwnSpecializeColor)
{
    const rules::CardScriptLibrary library;
    rules::CardFace own = faceOf(QStringLiteral("Own Color 4676"), QStringLiteral("1"));
    const rules::CardFace received = faceOf(QStringLiteral("Received Color 4676"), QStringLiteral("1"));
    const rules::CardFace *exchanged = serverrules::exchangedFaceForTest(library, &own, &received);
    ASSERT_TRUE(exchanged->specializeColor.isEmpty());

    own.specializeColor = QStringLiteral("BLUE");
    ASSERT_EQ(serverrules::exchangedFaceForTest(library, &own, &received), exchanged);
    EXPECT_EQ(exchanged->specializeColor, QStringLiteral("BLUE"));
}

} // namespace
