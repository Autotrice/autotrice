/** @file server_draft_test.cpp
 *  @brief The draft pod engine: submitted packs, pick-and-pass waves and drafted pools.
 *  @ingroup Tests
 */

#include "server_draft.h"

#include <QStringList>
#include <gtest/gtest.h>

namespace
{

PrereleasePoolCard card(const char *name)
{
    PrereleasePoolCard out;
    out.set_name(name);
    out.set_set("fra");
    out.set_collector_number("1");
    out.set_count(1);
    return out;
}

QList<PrereleasePoolCard> pack(std::initializer_list<const char *> names)
{
    QList<PrereleasePoolCard> out;
    for (const char *name : names) {
        out.append(card(name));
    }
    return out;
}

QList<QList<PrereleasePoolCard>> packs(int count, std::initializer_list<const char *> names)
{
    QList<QList<PrereleasePoolCard>> out;
    for (int i = 0; i < count; ++i) {
        out.append(pack(names));
    }
    return out;
}

QStringList namesOf(const QList<PrereleasePoolCard> &cards)
{
    QStringList out;
    for (const PrereleasePoolCard &c : cards) {
        out.append(QString::fromStdString(c.name()));
    }
    out.sort();
    return out;
}

} // namespace

TEST(ServerDraft, TheFirstRoundIsDealtOnlyWhenEverySeatSubmitted)
{
    Server_Draft draft({"a", "b", "c"});
    EXPECT_FALSE(draft.started());
    EXPECT_EQ(draft.submitPacks("a", packs(3, {"a1", "a2"})), Server_Draft::Status::Ok);
    EXPECT_FALSE(draft.started());
    EXPECT_EQ(draft.missingPacks(), QStringList({"b", "c"}));
    EXPECT_EQ(draft.submitPacks("b", packs(3, {"b1", "b2"})), Server_Draft::Status::Ok);
    EXPECT_FALSE(draft.started());
    EXPECT_EQ(draft.submitPacks("c", packs(3, {"c1", "c2"})), Server_Draft::Status::Ok);
    EXPECT_TRUE(draft.started());
    EXPECT_EQ(draft.packRound(), 1);
    EXPECT_EQ(draft.pickNumber(), 1);
    EXPECT_EQ(draft.packSize(), 2);
    EXPECT_EQ(namesOf(draft.currentPack("a")), QStringList({"a1", "a2"}));
}

TEST(ServerDraft, PacksMustBeCompleteOneCopyAndTheSameSize)
{
    Server_Draft draft({"a", "b"});
    EXPECT_EQ(draft.submitPacks("a", {pack({"a1", "a2"})}), Server_Draft::Status::BadPacks); // too few packs
    QList<PrereleasePoolCard> twoCopies;
    PrereleasePoolCard copy = card("a1");
    copy.set_count(2);
    twoCopies.append(copy);
    EXPECT_EQ(draft.submitPacks("a", {twoCopies, pack({"a2"}), pack({"a3"})}), Server_Draft::Status::BadPacks);
    PrereleasePoolCard noName;
    noName.set_count(1);
    EXPECT_EQ(draft.submitPacks("a", {{noName}, pack({"a2"}), pack({"a3"})}), Server_Draft::Status::BadPacks);
    EXPECT_EQ(draft.submitPacks("a", packs(3, {"a1", "a2"})), Server_Draft::Status::Ok);
    EXPECT_EQ(draft.submitPacks("b", packs(3, {"b1"})), Server_Draft::Status::BadPacks); // a different size
    EXPECT_EQ(draft.submitPacks("b", packs(3, {"b1", "b2"})), Server_Draft::Status::Ok);
}

// #4682: a card's text fields are bounded.
TEST(ServerDraft, AnOversizedCardNameIsRefused)
{
    Server_Draft draft({"a", "b"}, 3);
    const std::string name(256, 'x');
    EXPECT_EQ(draft.submitPacks("a", {pack({name.c_str()}), pack({"a2"}), pack({"a3"})}),
              Server_Draft::Status::BadPacks);
}

TEST(ServerDraft, ARefusedSubmissionDoesNotPinThePackSize)
{
    Server_Draft draft({"a", "b"});
    // The first pack is valid, the second is empty: the whole submission is refused...
    EXPECT_EQ(draft.submitPacks("a", {pack({"a1"}), pack({}), pack({"a2"})}), Server_Draft::Status::BadPacks);
    EXPECT_EQ(draft.packSize(), 0); // ...and it leaves no pack size behind.
    // A pack of another size inside one submission is refused the same way.
    EXPECT_EQ(draft.submitPacks("a", {pack({"a1"}), pack({"a2", "a3"}), pack({"a4"})}), Server_Draft::Status::BadPacks);
    EXPECT_EQ(draft.packSize(), 0);
    // The next valid submissions are accepted, for this seat and for the others.
    EXPECT_EQ(draft.submitPacks("a", packs(3, {"a1", "a2"})), Server_Draft::Status::Ok);
    EXPECT_EQ(draft.packSize(), 2);
    EXPECT_EQ(draft.submitPacks("b", packs(3, {"b1", "b2"})), Server_Draft::Status::Ok);
    EXPECT_TRUE(draft.started());
}

TEST(ServerDraft, ASecondSubmitOrAnUnknownPlayerIsRefused)
{
    Server_Draft draft({"a", "b"});
    EXPECT_EQ(draft.submitPacks("z", packs(3, {"z1"})), Server_Draft::Status::UnknownPlayer);
    EXPECT_EQ(draft.submitPacks("a", packs(3, {"a1"})), Server_Draft::Status::Ok);
    EXPECT_EQ(draft.submitPacks("a", packs(3, {"a2"})), Server_Draft::Status::AlreadySubmitted);
    EXPECT_EQ(draft.submitPacks("b", packs(3, {"b1"})), Server_Draft::Status::Ok);
}

TEST(ServerDraft, PicksPassLeftInTheFirstRoundAndRightInTheSecond)
{
    Server_Draft draft({"a", "b", "c"}, 2);
    ASSERT_EQ(draft.submitPacks("a", {pack({"a1", "a2", "a3"}), pack({"a4", "a5", "a6"})}), Server_Draft::Status::Ok);
    ASSERT_EQ(draft.submitPacks("b", {pack({"b1", "b2", "b3"}), pack({"b4", "b5", "b6"})}), Server_Draft::Status::Ok);
    ASSERT_EQ(draft.submitPacks("c", {pack({"c1", "c2", "c3"}), pack({"c4", "c5", "c6"})}), Server_Draft::Status::Ok);

    // Round 1 passes left: a opens a's pack, then c's, then b's.
    EXPECT_EQ(draft.pick("a", 0), Server_Draft::Status::Ok);
    EXPECT_EQ(draft.pick("b", 0), Server_Draft::Status::Ok);
    EXPECT_EQ(draft.pick("c", 0), Server_Draft::Status::Ok);
    EXPECT_EQ(namesOf(draft.currentPack("a")), QStringList({"c2", "c3"}));
    EXPECT_EQ(draft.pick("a", 0), Server_Draft::Status::Ok);
    EXPECT_EQ(draft.pick("b", 0), Server_Draft::Status::Ok);
    EXPECT_EQ(draft.pick("c", 0), Server_Draft::Status::Ok);
    EXPECT_EQ(namesOf(draft.currentPack("a")), QStringList({"b3"}));
    EXPECT_EQ(draft.pick("a", 0), Server_Draft::Status::Ok);
    EXPECT_EQ(draft.pick("b", 0), Server_Draft::Status::Ok);
    EXPECT_EQ(draft.pick("c", 0), Server_Draft::Status::Ok);
    EXPECT_EQ(namesOf(draft.pool("a")), QStringList({"a1", "b3", "c2"}));

    // Round 2 passes right: a opens its second pack, then b's, then c's.
    EXPECT_EQ(draft.packRound(), 2);
    EXPECT_EQ(draft.pickNumber(), 1);
    EXPECT_EQ(draft.pick("a", 0), Server_Draft::Status::Ok);
    EXPECT_EQ(draft.pick("b", 0), Server_Draft::Status::Ok);
    EXPECT_EQ(draft.pick("c", 0), Server_Draft::Status::Ok);
    EXPECT_EQ(namesOf(draft.currentPack("a")), QStringList({"b5", "b6"}));
}

TEST(ServerDraft, RefusalsLeaveTheDraftUnchanged)
{
    Server_Draft draft({"a", "b"});
    EXPECT_EQ(draft.pick("a", 0), Server_Draft::Status::NotStarted);
    ASSERT_EQ(draft.submitPacks("a", packs(3, {"a1", "a2"})), Server_Draft::Status::Ok);
    ASSERT_EQ(draft.submitPacks("b", packs(3, {"b1", "b2"})), Server_Draft::Status::Ok);
    EXPECT_EQ(draft.pick("z", 0), Server_Draft::Status::UnknownPlayer);
    EXPECT_EQ(draft.pick("a", 2), Server_Draft::Status::BadIndex);
    EXPECT_EQ(draft.pick("a", -1), Server_Draft::Status::BadIndex);
    EXPECT_EQ(draft.pick("a", 0), Server_Draft::Status::Ok);
    EXPECT_TRUE(draft.hasPickedThisWave("a"));
    EXPECT_EQ(draft.pick("a", 0), Server_Draft::Status::AlreadyPicked);
    EXPECT_EQ(draft.currentPack("a").size(), 1); // the refused picks took nothing
}

TEST(ServerDraft, TheLastPickOfTheLastPackCompletesTheDraft)
{
    Server_Draft draft({"a", "b"}, 1);
    ASSERT_EQ(draft.submitPacks("a", {pack({"a1", "a2"})}), Server_Draft::Status::Ok);
    ASSERT_EQ(draft.submitPacks("b", {pack({"b1", "b2"})}), Server_Draft::Status::Ok);
    EXPECT_FALSE(draft.complete());
    EXPECT_EQ(draft.pick("a", 0), Server_Draft::Status::Ok);
    EXPECT_EQ(draft.pick("b", 0), Server_Draft::Status::Ok);
    EXPECT_EQ(draft.pick("a", 0), Server_Draft::Status::Ok);
    EXPECT_FALSE(draft.complete());
    EXPECT_EQ(draft.pick("b", 0), Server_Draft::Status::Ok);
    EXPECT_TRUE(draft.complete());
    EXPECT_EQ(draft.pick("a", 0), Server_Draft::Status::WrongPhase);
}

TEST(ServerDraft, EverySubmittedCardIsDraftedExactlyOnce)
{
    Server_Draft draft({"a", "b", "c", "d"}, 3);
    QList<QStringList> submitted;
    for (int seat = 0; seat < 4; ++seat) {
        const QString name = QString(QChar('a' + seat));
        QList<QList<PrereleasePoolCard>> playerPacks;
        QStringList all;
        for (int round = 0; round < 3; ++round) {
            QList<PrereleasePoolCard> p;
            for (int i = 0; i < 5; ++i) {
                const QString cardName = QStringLiteral("%1%2-%3").arg(name).arg(round).arg(i);
                p.append(card(cardName.toLatin1().constData()));
                all.append(cardName);
            }
            playerPacks.append(p);
        }
        ASSERT_EQ(draft.submitPacks(name, playerPacks), Server_Draft::Status::Ok);
        submitted.append(all);
    }
    QStringList expected;
    for (const QStringList &list : submitted) {
        expected += list;
    }
    expected.sort();

    for (int wave = 0; wave < 5 * 3; ++wave) {
        for (const char *seat : {"a", "b", "c", "d"}) {
            ASSERT_EQ(draft.pick(seat, 0), Server_Draft::Status::Ok) << seat << " wave " << wave;
        }
    }
    EXPECT_TRUE(draft.complete());
    QStringList drafted;
    for (const char *seat : {"a", "b", "c", "d"}) {
        EXPECT_EQ(draft.pool(seat).size(), 15);
        drafted += namesOf(draft.pool(seat));
    }
    drafted.sort();
    EXPECT_EQ(drafted, expected);
}
