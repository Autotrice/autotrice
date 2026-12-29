/** @file t5_repeat_until_loop_test.cpp
 *  @brief t5a-repeat-until-loop: Repeat (until) loops: spliced-pass, check shapes, MaxRepeat, RepeatOptional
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"landa", "Name:Test Land A\nTypes:Land\n"},
    {"landb", "Name:Test Land B\nTypes:Land\n"},
    // Rally the Horde: exile one card a pass, go on while the imprinted card in exile is not a land.
    {"rally", "Name:Test Rally\nManaCost:B\nTypes:Artifact\nA:AB$ Repeat | Cost$ T | RepeatSubAbility$ DBClean | "
              "RepeatCheckSVar$ X | RepeatSVarCompare$ EQ0 | SubAbility$ DBGain\n"
              "SVar:DBClean:DB$ Cleanup | ClearImprinted$ True | SubAbility$ DBDig\n"
              "SVar:DBDig:DB$ Dig | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Exile | Imprint$ True\n"
              "SVar:X:Count$ValidExile Land.IsImprinted\nSVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    // Scalpelexis: exile two cards a pass, go on while two of them shared a name.
    {"sift", "Name:Test Sift\nManaCost:B\nTypes:Sorcery\nA:SP$ Repeat | RepeatSubAbility$ DBCleanDig | "
             "RepeatCheckSVar$ X | RepeatSVarCompare$ LTY | SubAbility$ DBGain\n"
             "SVar:DBCleanDig:DB$ Cleanup | ClearRemembered$ True | SubAbility$ DBDig\n"
             "SVar:DBDig:DB$ Dig | DigNum$ 2 | ChangeNum$ All | DestinationZone$ Exile | RememberChanged$ True\n"
             "SVar:X:Remembered$DifferentCardNames\nSVar:Y:Count$RememberedSize\n"
             "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    // Grindstone: the target player mills two cards a pass, go on while the two shared a name.
    {"grind", "Name:Test Grind\nManaCost:B\nTypes:Sorcery\nA:SP$ Repeat | ValidTgts$ Player | "
              "RepeatSubAbility$ DBCleanMill | RepeatCheckSVar$ X | RepeatSVarCompare$ LTY\n"
              "SVar:DBCleanMill:DB$ Cleanup | ClearRemembered$ True | SubAbility$ DBMill\n"
              "SVar:DBMill:DB$ Mill | Defined$ Targeted | NumCards$ 2 | RememberMilled$ True\n"
              "SVar:X:Remembered$DifferentCardNames\nSVar:Y:Count$RememberedSize\n"},
    // The same exile check, but the card stays in hand: its zone can't be planned, so it stays manual.
    {"handset", "Name:Test Hand Set\nManaCost:B\nTypes:Sorcery\nA:SP$ Repeat | RepeatSubAbility$ DBClean | "
                "RepeatCheckSVar$ X | RepeatSVarCompare$ EQ0\n"
                "SVar:DBClean:DB$ Cleanup | ClearImprinted$ True | SubAbility$ DBDig\n"
                "SVar:DBDig:DB$ Dig | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Hand | Imprint$ True\n"
                "SVar:X:Count$ValidExile Land.IsImprinted\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Rally", "Test Sift", "Test Grind", "Test Hand Set", "Test Land A", "Test Land A", "Test Land B"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class RepeatUntilLoopTest : public ::testing::Test
{
public:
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
};

/// Puts the named cards on top of @p player's library, the first name on top. A repeated name takes another copy.
void stackLibrary(Server_Player *player, std::initializer_list<const char *> names)
{
    QList<QString> reversed;
    for (const char *name : names) {
        reversed.prepend(QString::fromLatin1(name));
    }
    QSet<int> used;
    for (const QString &name : reversed) {
        Server_CardZone *from = nullptr;
        int index = -1;
        Server_Card *card = nullptr;
        for (const char *zoneName : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = RepeatUntilLoopTest::zone(player, zoneName)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name && !used.contains(cards[i]->getId())) {
                    from = RepeatUntilLoopTest::zone(player, zoneName);
                    index = i;
                    card = cards[i];
                    break;
                }
            }
            if (card) {
                break;
            }
        }
        ASSERT_NE(card, nullptr) << name.toStdString();
        used.insert(card->getId());
        if (from->getName() != ZoneNames::HAND) {
            // a card in the library is moved by its position, not its id
            CardToMove up;
            up.set_card_id(index);
            GameEventStorage ges;
            ASSERT_EQ(player->moveCard(ges, from, {&up}, RepeatUntilLoopTest::zone(player, ZoneNames::HAND), 0, 0),
                      Response::RespOk);
        }
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, RepeatUntilLoopTest::zone(player, ZoneNames::HAND), {&move},
                                   RepeatUntilLoopTest::zone(player, ZoneNames::DECK), 0, 0),
                  Response::RespOk);
    }
}

int inZone(Server_Player *player, const char *zoneName, const QString &name)
{
    int n = 0;
    for (Server_Card *card : player->getZones().value(zoneName)->getCards()) {
        n += card->getName() == name ? 1 : 0;
    }
    return n;
}

TEST_F(RepeatUntilLoopTest, AZoneSetCheckCountsThePlannedImprintInExile)
{
    startGame();
    Server_Player *p = players[0];
    stackLibrary(p, {"Test Bear", "Test Land A", "Test Land B"});
    Server_Card *artifact = put(p, "Test Rally");
    ASSERT_NE(artifact, nullptr);
    Command_ActivateAbility activate;
    activate.set_card_id(artifact->getId());
    activate.set_ability_index(0);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(p->cmdActivateAbility(activate, rc, ges), Response::RespOk);
    Server_Card *ability = zone(p, ZoneNames::STACK)->getCards().last();
    ASSERT_EQ(resolve(p, ability, ges), Response::RespOk);
    EXPECT_EQ(inZone(p, ZoneNames::EXILE, "Test Bear"), 1) << "the non-land pass goes on";
    EXPECT_EQ(inZone(p, ZoneNames::EXILE, "Test Land A"), 1) << "the land pass is the last";
    EXPECT_EQ(inZone(p, ZoneNames::EXILE, "Test Land B"), 0);
    EXPECT_EQ(p->getLifeTotal(), 41) << "the Repeat's own SubAbility runs once, after the passes";
}

TEST_F(RepeatUntilLoopTest, APlannedSetOperandIsReadAfterEachPass)
{
    startGame();
    Server_Player *p = players[0];
    stackLibrary(p, {"Test Land A", "Test Land A", "Test Land B", "Test Bear"});
    Server_Card *spell = put(p, "Test Sift", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    EXPECT_EQ(zone(p, ZoneNames::EXILE)->getCards().size(), 4) << "two passes, two cards each";
    EXPECT_EQ(p->getLifeTotal(), 41);
}

TEST_F(RepeatUntilLoopTest, TheLoopsOwnTargetHoldsForEveryPass)
{
    startGame();
    Server_Player *p = players[0];
    Server_Player *milled = players[1];
    stackLibrary(milled, {"Test Land A", "Test Land A", "Test Land B", "Test Bear"});
    Server_Card *spell = put(p, "Test Grind", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    Command_CreateArrow arrow;
    arrow.set_start_player_id(p->getPlayerId());
    arrow.set_start_zone(ZoneNames::STACK);
    arrow.set_start_card_id(spell->getId());
    arrow.set_target_player_id(milled->getPlayerId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(p->cmdCreateArrow(arrow, rc, ges), Response::RespOk);
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    EXPECT_EQ(zone(milled, ZoneNames::GRAVE)->getCards().size(), 4) << "two passes, two cards each";
}

TEST_F(RepeatUntilLoopTest, AZoneSetCheckOverACardStillInHandStaysManual)
{
    startGame();
    Server_Player *p = players[0];
    stackLibrary(p, {"Test Bear", "Test Land A"});
    Server_Card *spell = put(p, "Test Hand Set", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int hand = zone(p, ZoneNames::HAND)->getCards().size();
    const int library = zone(p, ZoneNames::DECK)->getCards().size();
    GameEventStorage ges;
    EXPECT_NE(resolve(p, spell, ges), Response::RespOk);
    EXPECT_EQ(zone(p, ZoneNames::HAND)->getCards().size(), hand);
    EXPECT_EQ(zone(p, ZoneNames::DECK)->getCards().size(), library);
}

TEST_F(RepeatUntilLoopTest, TheWholeLoopUndoesAsOneUnit)
{
    startGame();
    Server_Player *p = players[0];
    stackLibrary(p, {"Test Land A", "Test Land A", "Test Land B", "Test Bear"});
    Server_Card *spell = put(p, "Test Sift", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int library = zone(p, ZoneNames::DECK)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(p, undoEvents), Response::RespOk);
    EXPECT_EQ(zone(p, ZoneNames::DECK)->getCards().size(), library);
    EXPECT_EQ(zone(p, ZoneNames::EXILE)->getCards().size(), 0);
    EXPECT_EQ(p->getLifeTotal(), 40);
}

} // namespace
