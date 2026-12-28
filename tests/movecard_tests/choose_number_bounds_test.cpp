/** @file choose_number_bounds_test.cpp
 *  @brief J3: ChooseNumber bounds (32 cards): J3: ChooseNumber bounds (32 cards)
 *         Uses made-up scripts only.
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

#include <QList>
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
#include <libcockatrice/rules/choose_spec.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

/// Returns the lowest number unless the test queued draws: then each call takes the next one, so a number drawn
/// twice by mistake is visible as a different value.
class QuietRng : public RNG_Abstract
{
public:
    QList<unsigned int> queued;
    unsigned int rand(int min, int) override
    {
        return queued.isEmpty() ? static_cast<unsigned int>(min) : queued.takeFirst();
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    // The highest number is an SVar that counts the caster's hand when the choice is made.
    {"svarmax", "Name:Test Svar Max\nManaCost:1 U\nTypes:Sorcery\n"
                "A:SP$ ChooseNumber | Max$ Cap | SubAbility$ DBDraw\n"
                "SVar:DBDraw:DB$ Draw | NumCards$ X\nSVar:X:Count$ChosenNumber\n"
                "SVar:Cap:Count$ValidHand Card.YouOwn\n"},
    // Both bounds computed: an inline count for the highest, an SVar for the lowest.
    {"bothcomputed", "Name:Test Both Computed\nManaCost:1 U\nTypes:Sorcery\n"
                     "A:SP$ ChooseNumber | Min$ Floor | Max$ Count$ValidHand Card.YouOwn | SubAbility$ DBDraw\n"
                     "SVar:DBDraw:DB$ Draw | NumCards$ X\nSVar:X:Count$ChosenNumber\n"
                     "SVar:Floor:Count$YourLifeTotal/Minus.38\n"},
    // The range the bounds give is longer than a prompt lists.
    {"toolong", "Name:Test Too Long\nManaCost:1 U\nTypes:Sorcery\n"
                "A:SP$ ChooseNumber | Max$ Big | SubAbility$ DBDraw\n"
                "SVar:DBDraw:DB$ Draw | NumCards$ X\nSVar:X:Count$ChosenNumber\n"
                "SVar:Big:Count$YourLifeTotal/Plus.20\n"},
    // A bound the server can't read stays manual.
    {"unreadable", "Name:Test Unreadable\nManaCost:1 U\nTypes:Sorcery\n"
                   "A:SP$ ChooseNumber | Max$ Mystery | SubAbility$ DBDraw\n"
                   "SVar:DBDraw:DB$ Draw | NumCards$ X\nSVar:X:Count$ChosenNumber\n"
                   "SVar:Mystery:Count$NoSuchThing\n"},
    // A random number kept for the rest of the chain, then a link that asks the caster: answering replans the chain.
    {"randomreplan", "Name:Test Random Replan\nManaCost:1 U\nTypes:Sorcery\n"
                     "A:SP$ ChooseNumber | Min$ 0 | Max$ 9 | Random$ True | SubAbility$ DBAsk\n"
                     "SVar:DBAsk:DB$ ChooseColor | SubAbility$ DBDraw\n"
                     "SVar:DBDraw:DB$ Draw | NumCards$ X\nSVar:X:Count$ChosenNumber\n"},
    // Two identical random links on one spell: each planned link draws its own number.
    {"tworandom", "Name:Test Two Random\nManaCost:1 U\nTypes:Sorcery\n"
                  "A:SP$ ChooseNumber | Min$ 0 | Max$ 9 | Random$ True | RememberChosen$ True | SubAbility$ "
                  "DBSecond\n"
                  "SVar:DBSecond:DB$ ChooseNumber | Min$ 0 | Max$ 9 | Random$ True | RememberChosen$ True | "
                  "SubAbility$ DBDraw\n"
                  "SVar:DBDraw:DB$ Draw | NumCards$ X\nSVar:X:Count$RememberedNumber\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (const char *name : {"Test Svar Max", "Test Both Computed", "Test Too Long", "Test Unreadable",
                             "Test Random Replan", "Test Two Random"}) {
        deck.addCard(name, "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ChooseNumberBoundsTest : public ::testing::Test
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
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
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

    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }

    Response::ResponseCode answer(unsigned option, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(pendingId());
        cmd.add_option(option);
        ResponseContainer rc(0);
        return players[0]->cmdPromptResponse(cmd, rc, ges);
    }

    /// Puts @p count bears in the first player's hand (the opening hand isn't drawn here).
    void fillHand(int count)
    {
        for (int i = 0; i < count; ++i) {
            const QList<Server_Card *> cards = zone(players[0], ZoneNames::DECK)->getCards();
            int index = 0;
            while (index < cards.size() && cards[index]->getName() != QLatin1String("Test Bear")) {
                ++index;
            }
            ASSERT_LT(index, cards.size());
            CardToMove move;
            move.set_card_id(index);
            GameEventStorage ges;
            ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::DECK), {&move},
                                           zone(players[0], ZoneNames::HAND), 0, 0),
                      Response::RespOk);
        }
    }

    static QString noticeText(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }
};

int handSize(Server_Player *p)
{
    return p->getZones().value(ZoneNames::HAND)->getCards().size();
}

TEST_F(ChooseNumberBoundsTest, ParserAcceptsComputedBoundsOnlyWithTheFaceSvars)
{
    const rules::ScriptAbility link = rules::ScriptAbility::parse(QStringLiteral("SP$ ChooseNumber | Max$ Cap"));
    EXPECT_TRUE(rules::ChooseNumberSpec::parse(link).reasons.contains(QStringLiteral("choosenumber:bounds")));
    const QMap<QString, QString> svars{{QStringLiteral("Cap"), QStringLiteral("Count$ValidHand Card.YouOwn")}};
    const rules::ChooseNumberSpec spec = rules::ChooseNumberSpec::parse(link, &svars);
    EXPECT_TRUE(spec.reasons.isEmpty());
    EXPECT_EQ(spec.maxExpr, QStringLiteral("Cap"));
    const QMap<QString, QString> bad{{QStringLiteral("Cap"), QStringLiteral("Count$NoSuchThing")}};
    EXPECT_TRUE(rules::ChooseNumberSpec::parse(link, &bad).reasons.contains(QStringLiteral("choosenumber:bounds")));
}

TEST_F(ChooseNumberBoundsTest, AnSvarHighestNumberIsReadWhenTheChoiceIsMade)
{
    startGame();
    fillHand(5);
    Server_Card *spell = put(players[0], "Test Svar Max", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int hand = handSize(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.options.size(), hand + 1); // 0 .. hand
    GameEventStorage done;
    ASSERT_EQ(answer(2, done), Response::RespOk) << noticeText(done).toStdString();
    EXPECT_EQ(handSize(players[0]), hand + 2);
}

TEST_F(ChooseNumberBoundsTest, BothBoundsComputedAndTheResolveUndoesAsOneUnit)
{
    startGame();
    fillHand(5);
    Server_Card *spell = put(players[0], "Test Both Computed", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int hand = handSize(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.options.size(), hand - 2 + 1); // 2 .. hand
    GameEventStorage done;
    ASSERT_EQ(answer(1, done), Response::RespOk) << noticeText(done).toStdString(); // the second option: 3
    EXPECT_EQ(handSize(players[0]), hand + 3);
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), hand);
}

TEST_F(ChooseNumberBoundsTest, ARangeTooLongOrAnUnreadableBoundIsRefusedAndChangesNothing)
{
    startGame();
    for (const char *name : {"Test Too Long", "Test Unreadable"}) {
        Server_Card *spell = put(players[0], name, ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        const int hand = handSize(players[0]);
        GameEventStorage ges;
        resolve(players[0], spell, ges);
        EXPECT_EQ(game->getPendingResolve(), nullptr) << name;
        EXPECT_EQ(handSize(players[0]), hand) << name;
    }
}

TEST_F(ChooseNumberBoundsTest, AutomationOffAsksNothing)
{
    startGame(false, false);
    Server_Card *spell = put(players[0], "Test Svar Max", ZoneNames::STACK);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

TEST_F(ChooseNumberBoundsTest, ARandomNumberKeepsItsDrawAcrossAReplanAndUndoRedo)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Random Replan", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int hand = handSize(players[0]);
    testRng.queued = {2, 5, 7, 9}; // a second draw would take the next one
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage done;
    ASSERT_EQ(answer(0, done), Response::RespOk) << noticeText(done).toStdString();
    EXPECT_EQ(handSize(players[0]), hand + 2) << "the number drawn first is the one the replan keeps";
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), hand);
    // Redo: the same resolve plans again and must read the kept draw instead of taking the next RNG value.
    GameEventStorage redo;
    ASSERT_EQ(resolve(players[0], spell, redo), Response::RespOk) << noticeText(redo).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage redoDone;
    ASSERT_EQ(answer(0, redoDone), Response::RespOk) << noticeText(redoDone).toStdString();
    EXPECT_EQ(handSize(players[0]), hand + 2) << "undo plus redo keeps the number too";
}

TEST_F(ChooseNumberBoundsTest, TwoIdenticalRandomLinksDrawTheirOwnNumber)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Two Random", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int hand = handSize(players[0]);
    testRng.queued = {3, 6};
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(handSize(players[0]), hand + 6) << "the second link draws its own number instead of sharing the first's";
}

} // namespace
