/** @file derived_face_cache_test.cpp
 *  @brief #4676: the server's caches of derived faces (prototyped, text box stripped, text boxes exchanged) follow any
 *         edit of a source face and rebuild in place, so a pointer handed out earlier reads the fresh face.
 *  @ingroup Tests
 */

#include "game/server_rules_support.h"

#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>

RNG_Abstract *rng = nullptr;

namespace
{
const QString kVar = QStringLiteral("X");

rules::CardFace faceOf(const QString &name, const QString &amount)
{
    const QString text = QStringLiteral("Name:%1\nManaCost:5\nTypes:Creature Bear\nPT:4/4\nK:Prototype:2 U:1:1\n"
                                        "A:AB$ Draw | Cost$ T | NumCards$ X\nSVar:X:Number$%2\n")
                             .arg(name, amount);
    return rules::CardScript::parse(text).faces[0];
}
} // namespace

TEST(DerivedFaceCacheTest, StrippedFaceFollowsAnSVarValueAndSpecializeColor)
{
    rules::CardFace printed = faceOf(QStringLiteral("Stripped 4676"), QStringLiteral("1"));
    const rules::CardFace *stripped = serverrules::strippedFaceForTest(&printed);
    ASSERT_EQ(stripped->svars.value(kVar), QStringLiteral("Number$1"));
    ASSERT_TRUE(stripped->abilities.isEmpty());

    printed.svars[kVar] = QStringLiteral("Number$2");
    ASSERT_EQ(serverrules::strippedFaceForTest(&printed), stripped) << "rebuilt in place";
    EXPECT_EQ(stripped->svars.value(kVar), QStringLiteral("Number$2"));

    printed.specializeColor = QStringLiteral("BLUE");
    ASSERT_EQ(serverrules::strippedFaceForTest(&printed), stripped);
    EXPECT_EQ(stripped->specializeColor, QStringLiteral("BLUE"));
}

TEST(DerivedFaceCacheTest, ExchangedFaceFollowsAReceivedSVarValue)
{
    rules::CardFace own = faceOf(QStringLiteral("Own 4676"), QStringLiteral("1"));
    own.svars.clear();
    rules::CardFace received = faceOf(QStringLiteral("Received 4676"), QStringLiteral("1"));
    const rules::CardFace *exchanged = serverrules::exchangedFaceForTest(&own, &received);
    ASSERT_EQ(exchanged->svars.value(kVar), QStringLiteral("Number$1"));

    received.svars[kVar] = QStringLiteral("Number$2");
    ASSERT_EQ(received.svars.size(), 1) << "the count stays the same";
    ASSERT_EQ(serverrules::exchangedFaceForTest(&own, &received), exchanged) << "rebuilt in place";
    EXPECT_EQ(exchanged->svars.value(kVar), QStringLiteral("Number$2"));
}

TEST(DerivedFaceCacheTest, ExchangedFaceFollowsOwnSpecializeColor)
{
    rules::CardFace own = faceOf(QStringLiteral("Own Color 4676"), QStringLiteral("1"));
    const rules::CardFace received = faceOf(QStringLiteral("Received Color 4676"), QStringLiteral("1"));
    const rules::CardFace *exchanged = serverrules::exchangedFaceForTest(&own, &received);
    ASSERT_TRUE(exchanged->specializeColor.isEmpty());

    own.specializeColor = QStringLiteral("BLUE");
    ASSERT_EQ(serverrules::exchangedFaceForTest(&own, &received), exchanged);
    EXPECT_EQ(exchanged->specializeColor, QStringLiteral("BLUE"));
}
