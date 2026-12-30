/** @file t8_1034_dance_with_calamity_test.cpp
 *  @brief Tests for an optional Repeat in a GenericChoice branch: support verdicts, runtime pauses and refusals.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

class QuietRng : public RNG_Abstract
{
public:
    unsigned int rand(int min, int) override
    {
        return static_cast<unsigned int>(min);
    }
};

class QuietUserInterface : public Server_AbstractUserInterface
{
public:
    QuietUserInterface(Server *_server, const ServerInfo_User &_userInfo) : Server_AbstractUserInterface(_server)
    {
        setUserInfo(_userInfo);
    }
    int getLastCommandTime() const override
    {
        return 0;
    }
    bool addSaidMessageSize(int) override
    {
        return true;
    }
    void sendProtocolItem(const Response &) override
    {
    }
    void sendProtocolItem(const SessionEvent &) override
    {
    }
    void sendProtocolItem(const GameEventContainer &) override
    {
    }
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

const char *kScripts[][2] = {
    {"head",
     "Name:Test Head\nManaCost:1\nTypes:Sorcery\nA:SP$ GenericChoice | Choices$ DBRepeat,DBGain | Defined$ You\n"
     "SVar:DBRepeat:DB$ Repeat | RepeatSubAbility$ DBDig | RepeatOptional$ True\n"
     "SVar:DBDig:DB$ Dig | DigNum$ 1 | Reveal$ True | ChangeNum$ All | ChangeValid$ Card | DestinationZone$ Exile\n"
     "SVar:DBGain:DB$ GainLife | LifeAmount$ 1\n"},
    {"three", "Name:Test Three\nManaCost:2 R\nTypes:Sorcery\nA:SP$ GainLife | LifeAmount$ 1\n"},
    {"thirteen", "Name:Test Thirteen\nManaCost:10 R R R\nTypes:Sorcery\nA:SP$ GainLife | LifeAmount$ 1\n"},
    {"land", "Name:Test Land\nTypes:Land\n"},
};

QString danceText()
{
    QFile file(QProcessEnvironment::systemEnvironment().value(QStringLiteral("FORGE_CARDSFOLDER")) +
               QStringLiteral("/d/dance_with_calamity.txt"));
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return {};
    }
    return QString::fromUtf8(file.readAll());
}

// the card that fills the library; a test sets it to control what the loop exiles
const char *gFiller = "Test Three";

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard(i == 0 ? "Dance with Calamity" : (i == 1 ? "Test Head" : gFiller), "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T81034DanceWithCalamityTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        // The runtime tests resolve the real Forge script, so they skip when FORGE_CARDSFOLDER is unset.
        if (danceText().isEmpty()) {
            GTEST_SKIP() << "FORGE_CARDSFOLDER is not set";
        }
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        server.library.addScript("dance", danceText());
        for (int i = 0; i < 3; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
    }

    void TearDown() override
    {
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    void startGame(bool commander = false, bool automate = true)
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 3,
                          .gameTypes = QList<int>(),
                          .onlyBuddies = false,
                          .onlyRegistered = false,
                          .spectatorsAllowed = false,
                          .spectatorsNeedPassword = false,
                          .spectatorsCanTalk = false,
                          .spectatorsSeeEverything = false,
                          .startingLifeTotal = 40,
                          .shareDecklistsOnLoad = false,
                          .shufflePlayers = false,
                          .commanderRules = commander,
                          .automateCardEffects = automate};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 3; ++i) {
            players[i] = qobject_cast<Server_Player *>(all.value(i));
            ASSERT_NE(players[i], nullptr);
            Command_DeckSelect cmd;
            cmd.set_deck(makeDeck());
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, to)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, to)->getCards()) {
                        if (!before.contains(moved)) {
                            return moved;
                        }
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

public:
    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

QStringList reasonsOf(const QString &text)
{
    const rules::FaceSupport support = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
    QStringList all;
    for (const auto &ability : support.abilities) {
        all.append(ability.reasons);
    }
    return all;
}

TEST(T81034DanceWithCalamitySupport, TheRealScriptIsFullySupported)
{
    // Both branches resolve: the loop, or the Play with the loop skipped (its memory is empty, #4406). This one reads
    // the card file, so it skips when FORGE_CARDSFOLDER is unset.
    const QString text = danceText();
    if (text.isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER is not set";
    }
    const QStringList reasons = reasonsOf(text);
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(',').toStdString();
}

TEST(T81034DanceWithCalamitySupport, ANonLoopBranchBesideAnOptionalRepeatIsSupported)
{
    // #4406: picking the non-loop branch resolves with the loop's memory produced and empty, so the checker supports
    // the shape with no card file needed.
    const QString text = QStringLiteral(
        "Name:T\nManaCost:1\nTypes:Sorcery\nA:SP$ GenericChoice | Choices$ DBRepeat,DBGain | Defined$ You\n"
        "SVar:DBGain:DB$ GainLife | LifeAmount$ 1\n"
        "SVar:DBRepeat:DB$ Repeat | RepeatSubAbility$ DBDig | RepeatOptional$ True\n"
        "SVar:DBDig:DB$ Dig | DigNum$ 1 | Reveal$ True | ChangeNum$ All | ChangeValid$ Card | DestinationZone$ "
        "Exile\n");
    const QStringList reasons = reasonsOf(text);
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(',').toStdString();
}

TEST(T81034DanceWithCalamitySupport, ARepeatInAChoiceThatRemembersNothingStaysRefused)
{
    QString text = danceText();
    if (text.isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER is not set";
    }
    text.replace(QStringLiteral(" | RememberChanged$ True"), QString());
    const QStringList reasons = reasonsOf(text);
    EXPECT_TRUE(reasons.contains(QStringLiteral("param:Play.nothing-remembered"))) << reasons.join(',').toStdString();
}

Response::ResponseCode answer(Server_Player *player, Server_Game *game, const QList<unsigned> &options)
{
    Command_PromptResponse cmd;
    cmd.set_prompt_id(game->getPendingResolve()->promptId);
    for (const unsigned option : options) {
        cmd.add_option(option);
    }
    ResponseContainer rc(0);
    GameEventStorage ges;
    return player->cmdPromptResponse(cmd, rc, ges);
}

QList<int> idsOf(const Server_CardZone *zone)
{
    QList<int> ids;
    for (const Server_Card *card : zone->getCards()) {
        ids.append(card->getId());
    }
    return ids;
}

/// Resolves the spell, takes the loop branch, exiles @p exiles cards (one pass each) and stops asking.
void runLoop(Server_Player *p, Server_Game *game, Server_Card *spell, int exiles, GameEventStorage &ges)
{
    ASSERT_EQ(T81034DanceWithCalamityTest::resolve(p, spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "asked which branch";
    ASSERT_EQ(answer(p, game, {0}), Response::RespOk);
    for (int i = 1; i <= exiles; ++i) {
        ASSERT_NE(game->getPendingResolve(), nullptr) << "asked whether to exile again, pass " << i;
        ASSERT_EQ(answer(p, game, {i < exiles ? 0u : 1u}), Response::RespOk);
    }
}

TEST_F(T81034DanceWithCalamityTest, ExilesThreeThenCastsTwoFreeAndUndoPutsEverythingBack)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Dance with Calamity", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const QList<int> deckBefore = idsOf(zone(p, ZoneNames::DECK));
    GameEventStorage ges;
    runLoop(p, game, spell, 3, ges);
    EXPECT_EQ(zone(p, ZoneNames::DECK)->getCards().size(), deckBefore.size() - 3);
    EXPECT_EQ(zone(p, ZoneNames::EXILE)->getCards().size(), 3);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr) << "asked which exiled spells to cast";
    EXPECT_EQ(pending->spec.options.size(), 3) << "total mana value 9 is within 13";
    ASSERT_EQ(answer(p, game, {0, 1}), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(zone(p, ZoneNames::EXILE)->getCards().size(), 1) << "two were cast";
    EXPECT_EQ(zone(p, ZoneNames::STACK)->getCards().size(), 2);
    EXPECT_EQ(p->getLifeTotal(), 40) << "cast, not resolved";
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(p, undoGes), Response::RespOk);
    EXPECT_EQ(zone(p, ZoneNames::EXILE)->getCards().size(), 0);
    EXPECT_EQ(zone(p, ZoneNames::STACK)->getCards().size(), 1) << "only Dance with Calamity is back on the stack";
    EXPECT_EQ(idsOf(zone(p, ZoneNames::DECK)), deckBefore);
}

TEST_F(T81034DanceWithCalamityTest, ATotalOverThirteenCastsNothing)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Dance with Calamity", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    runLoop(p, game, spell, 5, ges); // five cards of mana value 3: 15
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "nothing may be cast";
    EXPECT_EQ(zone(p, ZoneNames::EXILE)->getCards().size(), 5);
    EXPECT_EQ(zone(p, ZoneNames::STACK)->getCards().size(), 0);
}

TEST_F(T81034DanceWithCalamityTest, AHeadChoiceWithAnOptionalRepeatPausesBetweenPasses)
{
    // the caster's choice opens the chain: the loop branch asks again after each pass, the same as behind a Shuffle
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Head", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    runLoop(p, game, spell, 2, ges);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(zone(p, ZoneNames::EXILE)->getCards().size(), 2);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(p, undoGes), Response::RespOk);
    EXPECT_EQ(zone(p, ZoneNames::EXILE)->getCards().size(), 0);
}

TEST(T81034DanceWithCalamitySupport, AShuffleThatDoesNotOpenTheChoiceStaysRefused)
{
    // a Shuffle that is not followed by the choice with the loop gets no exemption
    const QString text = QStringLiteral(
        "Name:T\nManaCost:1\nTypes:Sorcery\nA:SP$ Shuffle | Defined$ You | SubAbility$ DBGain\n"
        "SVar:DBGain:DB$ GainLife | LifeAmount$ 1 | SubAbility$ DBChoose\n"
        "SVar:DBChoose:DB$ GenericChoice | Choices$ DBRepeat,DBGain2 | Defined$ You\n"
        "SVar:DBGain2:DB$ GainLife | LifeAmount$ 2\n"
        "SVar:DBRepeat:DB$ Repeat | RepeatSubAbility$ DBDig | RepeatOptional$ True\n"
        "SVar:DBDig:DB$ Dig | DigNum$ 1 | Reveal$ True | ChangeNum$ All | ChangeValid$ Card | DestinationZone$ "
        "Exile\n");
    const QStringList reasons = reasonsOf(text);
    EXPECT_TRUE(reasons.contains(QStringLiteral("repeat:optional-no-pause"))) << reasons.join(',').toStdString();
}

TEST(T81034DanceWithCalamitySupport, AChoiceAfterANonHeadShuffleStaysRefused)
{
    // The server follows a chain link by link only when a Shuffle opens it; Draw | Shuffle | choice is refused when it
    // resolves, so the verdict must refuse it too.
    const QString text = QStringLiteral(
        "Name:T\nManaCost:1\nTypes:Sorcery\nA:SP$ Draw | Defined$ You | NumCards$ 1 | SubAbility$ DBShuf\n"
        "SVar:DBShuf:DB$ Shuffle | Defined$ You | SubAbility$ DBChoose\n"
        "SVar:DBChoose:DB$ GenericChoice | Choices$ DBRepeat,DBGain | Defined$ You\n"
        "SVar:DBGain:DB$ GainLife | LifeAmount$ 1\n"
        "SVar:DBRepeat:DB$ Repeat | RepeatSubAbility$ DBDig | RepeatOptional$ True\n"
        "SVar:DBDig:DB$ Dig | DigNum$ 1 | Reveal$ True | ChangeNum$ All | ChangeValid$ Card | DestinationZone$ "
        "Exile\n");
    const QStringList reasons = reasonsOf(text);
    EXPECT_TRUE(reasons.contains(QStringLiteral("repeat:optional-no-pause"))) << reasons.join(',').toStdString();
}

TEST(T81034DanceWithCalamitySupport, ALaterShuffleInAShuffleHeadedChainStaysRefused)
{
    // Only the link that opens the chain is exempt; a second Shuffle after a plain link is refused when it resolves.
    const QString text = QStringLiteral(
        "Name:T\nManaCost:1\nTypes:Sorcery\nA:SP$ Shuffle | Defined$ You | SubAbility$ DBGain\n"
        "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 1 | SubAbility$ DBShuf\n"
        "SVar:DBShuf:DB$ Shuffle | Defined$ You | SubAbility$ DBChoose\n"
        "SVar:DBChoose:DB$ GenericChoice | Choices$ DBRepeat,DBGain2 | Defined$ You\n"
        "SVar:DBGain2:DB$ GainLife | LifeAmount$ 2\n"
        "SVar:DBRepeat:DB$ Repeat | RepeatSubAbility$ DBDig | RepeatOptional$ True\n"
        "SVar:DBDig:DB$ Dig | DigNum$ 1 | Reveal$ True | ChangeNum$ All | ChangeValid$ Card | DestinationZone$ "
        "Exile\n");
    const QStringList reasons = reasonsOf(text);
    EXPECT_TRUE(reasons.contains(QStringLiteral("repeat:optional-no-pause"))) << reasons.join(',').toStdString();
}

/// Takes the library's filler cards from the deck top by exiling @p exiles of them through the loop branch.
class T81034DanceFillerTest : public T81034DanceWithCalamityTest
{
protected:
    void TearDown() override
    {
        gFiller = "Test Three";
        T81034DanceWithCalamityTest::TearDown();
    }
};

TEST_F(T81034DanceFillerTest, ATotalOfExactlyThirteenStillCasts)
{
    gFiller = "Test Thirteen";
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Dance with Calamity", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_NE(put(p, "Test Head", ZoneNames::HAND), nullptr); // keep the loop's pass off the one-mana card
    GameEventStorage ges;
    runLoop(p, game, spell, 1, ges); // one card of mana value 13: the LE13 boundary
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr) << "13 is within 13, so the exiled spell is offered";
    EXPECT_EQ(pending->spec.options.size(), 2) << "one exiled spell: asked yes or no";
    ASSERT_EQ(answer(p, game, {0}), Response::RespOk) << "yes";
    EXPECT_EQ(zone(p, ZoneNames::STACK)->getCards().size(), 1) << "cast without paying its cost";
    EXPECT_EQ(zone(p, ZoneNames::EXILE)->getCards().size(), 0);
}

TEST_F(T81034DanceFillerTest, DecliningTheCastLeavesTheExiledCardsInExile)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Dance with Calamity", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_NE(put(p, "Test Head", ZoneNames::HAND), nullptr);
    GameEventStorage ges;
    runLoop(p, game, spell, 2, ges);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer(p, game, {}), Response::RespOk) << "cast none";
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(zone(p, ZoneNames::EXILE)->getCards().size(), 2);
    EXPECT_EQ(zone(p, ZoneNames::STACK)->getCards().size(), 0);
}

TEST_F(T81034DanceFillerTest, ANonSpellExiledCardIsNotOffered)
{
    gFiller = "Test Land";
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Dance with Calamity", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_NE(put(p, "Test Head", ZoneNames::HAND), nullptr);
    GameEventStorage ges;
    runLoop(p, game, spell, 2, ges);
    EXPECT_EQ(zone(p, ZoneNames::EXILE)->getCards().size(), 2);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "lands are not spells, so there is nothing to cast";
    EXPECT_EQ(zone(p, ZoneNames::STACK)->getCards().size(), 0);
}

TEST_F(T81034DanceFillerTest, PickingThePlayBranchResolvesWithNothingExiledOrCast)
{
    // The Play branch picked with no loop run (#4406): the loop's memory counts as produced and empty, so the Play
    // reads an empty set and casts nothing; the resolve is fine and undo puts the spell back.
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Dance with Calamity", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int deckSize = zone(p, ZoneNames::DECK)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(answer(p, game, {1}), Response::RespOk) << "the Play branch";
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(zone(p, ZoneNames::EXILE)->getCards().size(), 0);
    EXPECT_EQ(zone(p, ZoneNames::DECK)->getCards().size(), deckSize);
    EXPECT_EQ(zone(p, ZoneNames::STACK)->getCards().size(), 0) << "nothing cast, and the spell has resolved";
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(p, undoGes), Response::RespOk);
    EXPECT_EQ(zone(p, ZoneNames::EXILE)->getCards().size(), 0);
    EXPECT_EQ(zone(p, ZoneNames::DECK)->getCards().size(), deckSize);
    EXPECT_EQ(zone(p, ZoneNames::STACK)->getCards().size(), 1) << "the spell is back on the stack";
}

TEST(T81034DanceWithCalamitySupport, AChoiceWithTwoOptionalRepeatBranchesStaysRefused)
{
    // The resolver splices the first branch whose pass matches, not the picked one: one loop branch per choice.
    const QString text = QStringLiteral(
        "Name:T\nManaCost:1\nTypes:Sorcery\nA:SP$ GenericChoice | Choices$ DBRepeat,DBRepeat2 | Defined$ You\n"
        "SVar:DBRepeat:DB$ Repeat | RepeatSubAbility$ DBDig | RepeatOptional$ True\n"
        "SVar:DBRepeat2:DB$ Repeat | RepeatSubAbility$ DBDig | RepeatOptional$ True\n"
        "SVar:DBDig:DB$ Dig | DigNum$ 1 | Reveal$ True | ChangeNum$ All | ChangeValid$ Card | DestinationZone$ "
        "Exile\n");
    const QStringList reasons = reasonsOf(text);
    EXPECT_TRUE(reasons.contains(QStringLiteral("repeat:choice-two-loops"))) << reasons.join(',').toStdString();
}

} // namespace
