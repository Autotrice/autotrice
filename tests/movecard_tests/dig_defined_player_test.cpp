/** @file dig_defined_player_test.cpp
 *  @brief W22-13 Dig/DigUntil Defined$ players: Triggered/Remembered/Target/Enchanted player Defined$ forms on DigUntil
 * and Dig. Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_gap_recorder.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_game_say.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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
    {"forest", "Name:Test Forest\nTypes:Basic Land Forest\n"},
    {"aura_diguntil",
     "Name:Test Aura DigUntil\nManaCost:1 U\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
     "A:AB$ DigUntil | Cost$ T | Defined$ EnchantedController | Valid$ Card.Land | FoundDestination$ Hand | "
     "RevealedDestination$ Library | RevealRandomOrder$ True\n"},
    {"aura_dig",
     "Name:Test Aura Dig\nManaCost:1 U\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
     "A:AB$ Dig | Cost$ T | Defined$ EnchantedController | DigNum$ 2 | ChangeNum$ 1 | DestinationZone$ Hand | "
     "DestinationZone2$ Library\n"},
    {"attack_trig_diguntil",
     "Name:Test Attack DigUntil\nManaCost:2 G\nTypes:Enchantment\n"
     "T:Mode$ Attacks | ValidCard$ Creature | Execute$ TrigDig\n"
     "SVar:TrigDig:DB$ DigUntil | Defined$ TriggeredAttackingPlayer | Valid$ Card.Land | "
     "FoundDestination$ Battlefield | RevealedDestination$ Library | RevealRandomOrder$ True\n"},
    {"tap_trig_dig", "Name:Test Tap Trigger Dig\nManaCost:2 U\nTypes:Enchantment\n"
                     "T:Mode$ Taps | ValidCard$ Creature | Execute$ TrigDig\n"
                     "SVar:TrigDig:DB$ Dig | Defined$ TriggeredCardController | DigNum$ 2 | ChangeNum$ 1 | "
                     "DestinationZone$ Hand | DestinationZone2$ Library\n"},
    {"repeat_players_diguntil",
     "Name:Test Repeat Opponents DigUntil\nManaCost:2 G\nTypes:Sorcery\n"
     "A:SP$ RepeatEach | RepeatPlayers$ Opponent | RepeatSubAbility$ DBDig\n"
     "SVar:DBDig:DB$ DigUntil | Defined$ Player.IsRemembered | Valid$ Card.Land | FoundDestination$ Hand | "
     "RevealedDestination$ Library | RevealRandomOrder$ True\n"},
    {"repeat_cards_diguntil",
     "Name:Test Repeat Cards DigUntil\nManaCost:2 G\nTypes:Sorcery\n"
     "A:SP$ RepeatEach | RepeatCards$ Creature | Zone$ Battlefield | RepeatSubAbility$ DBDig\n"
     "SVar:DBDig:DB$ DigUntil | Defined$ RememberedController | Valid$ Card.Land | FoundDestination$ Hand | "
     "RevealedDestination$ Library | RevealRandomOrder$ True\n"},
    {"targeted_diguntil", "Name:Test Targeted DigUntil\nManaCost:1 U\nTypes:Sorcery\n"
                          "A:SP$ TargetOnly | ValidTgts$ Player | SubAbility$ DBDig\n"
                          "SVar:DBDig:DB$ DigUntil | Defined$ Targeted | Valid$ Card.Land | FoundDestination$ Hand | "
                          "RevealedDestination$ Library | RevealRandomOrder$ True\n"},
    {"targeted_dig", "Name:Test Targeted Dig\nManaCost:1 U\nTypes:Sorcery\n"
                     "A:SP$ TargetOnly | ValidTgts$ Player | SubAbility$ DBDig\n"
                     "SVar:DBDig:DB$ Dig | Defined$ Targeted | DigNum$ 2 | ChangeNum$ 1 | DestinationZone$ Hand | "
                     "DestinationZone2$ Library\n"},
    {"opponents_dig", "Name:Test Opponents Dig\nManaCost:2 U\nTypes:Sorcery\n"
                      "A:SP$ Dig | Defined$ Opponent | DigNum$ 2 | ChangeNum$ 1 | DestinationZone$ Hand | "
                      "DestinationZone2$ Library\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 12; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Forest", "main");
    }
    for (const char *name : {"Test Aura DigUntil", "Test Aura Dig", "Test Attack DigUntil", "Test Tap Trigger Dig",
                             "Test Repeat Opponents DigUntil", "Test Repeat Cards DigUntil", "Test Targeted DigUntil",
                             "Test Targeted Dig", "Test Opponents Dig"}) {
        deck.addCard(name, "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DigDefinedPlayerTest : public ::testing::Test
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

    void startGame(int playerCount = 3, bool commander = false, bool automate = true)
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = playerCount,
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
        for (int i = 0; i < playerCount; ++i) {
            game->addPlayer(uis[i], rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < playerCount; ++i) {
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

    static QList<int> libraryIds(Server_Player *player)
    {
        QList<int> ids;
        for (const Server_Card *card : zone(player, ZoneNames::DECK)->getCards()) {
            ids.append(card->getId());
        }
        return ids;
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

    static void putTop(Server_Player *player, const QString &name)
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                if (i == 0) {
                    return;
                }
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, deck, 0, 0), Response::RespOk);
                return;
            }
        }
        put(player, name, ZoneNames::DECK);
    }

    static void attach(Server_Player *owner, Server_Card *aura, Server_Player *hostPlayer, Server_Card *host)
    {
        Command_AttachCard cmd;
        cmd.set_start_zone(ZoneNames::TABLE);
        cmd.set_card_id(aura->getId());
        cmd.set_target_player_id(hostPlayer->getPlayerId());
        cmd.set_target_zone(ZoneNames::TABLE);
        cmd.set_target_card_id(host->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(owner->cmdAttachCard(cmd, rc, ges), Response::RespOk);
    }

    static void pointArrowToPlayer(Server_Player *caster, Server_Card *spell, Server_Player *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(caster->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getPlayerId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(caster->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
    }

    static Response::ResponseCode activate(Server_Player *player, Server_Card *source, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(source->getId());
        cmd.set_ability_index(0);
        ResponseContainer rc(0);
        return player->cmdActivateAbility(cmd, rc, ges);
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

    static Response::ResponseCode
    answer(Server_Player *player, unsigned promptId, unsigned option, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        cmd.add_option(option);
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    static Server_Card *lastStackCard(Server_Player *player)
    {
        const QList<Server_Card *> &cards = zone(player, ZoneNames::STACK)->getCards();
        return cards.isEmpty() ? nullptr : cards.last();
    }

    static void declareAndConfirmAttack(Server_Player *attacker, Server_Card *creature, Server_Player *defender)
    {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(creature->getId());
        cmd.set_defender_player_id(defender->getPlayerId());
        cmd.set_defender_card_id(-1);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(attacker->cmdDeclareAttacker(cmd, rc, ges), Response::RespOk);

        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::ATTACKERS);
        confirm.set_unconfirm(false);
        GameEventStorage cges;
        ASSERT_EQ(attacker->cmdConfirmCombat(confirm, rc, cges), Response::RespOk);
    }

    static void setPhase(Server_Player *player, int phase)
    {
        Command_SetActivePhase cmd;
        cmd.set_phase(phase);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(player->cmdSetActivePhase(cmd, rc, ges), Response::RespOk);
    }

    static void nextTurn(Server_Player *player)
    {
        Command_NextTurn cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(player->cmdNextTurn(cmd, rc, ges), Response::RespOk);
    }
};

TEST_F(DigDefinedPlayerTest, DigUntilEnchantedControllerDigsHostControllerLibraryAndUndoes)
{
    startGame(2);
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *aura = put(players[0], "Test Aura DigUntil");
    attach(players[0], aura, players[1], bear);

    // Put a Forest below two Bears on top of players[1]'s library.
    putTop(players[1], "Test Forest");
    putTop(players[1], "Test Bear");
    putTop(players[1], "Test Bear");
    const QList<int> beforeP0 = libraryIds(players[0]);
    const QList<int> beforeP1 = libraryIds(players[1]);
    const int handBeforeP1 = zone(players[1], ZoneNames::HAND)->getCards().size();

    GameEventStorage actGes;
    ASSERT_EQ(activate(players[0], aura, actGes), Response::RespOk);
    Server_Card *offer = lastStackCard(players[0]);
    ASSERT_NE(offer, nullptr);

    GameEventStorage resGes;
    ASSERT_EQ(resolve(players[0], offer, resGes), Response::RespOk);
    EXPECT_EQ(libraryIds(players[0]), beforeP0);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), handBeforeP1 + 1);
    EXPECT_EQ(libraryIds(players[1]).size(), beforeP1.size() - 1);

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(libraryIds(players[1]), beforeP1);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), handBeforeP1);
}

TEST_F(DigDefinedPlayerTest, DigUntilTriggeredAttackingPlayerDigsAndUndoes)
{
    startGame(2);
    put(players[0], "Test Attack DigUntil");
    Server_Card *bear = put(players[1], "Test Bear");
    putTop(players[1], "Test Forest");
    putTop(players[1], "Test Bear");
    const QList<int> beforeP1 = libraryIds(players[1]);
    const int tableBeforeP1 = zone(players[1], ZoneNames::TABLE)->getCards().size();

    nextTurn(players[0]);    // players[1]'s turn
    setPhase(players[1], 5); // Declare Attackers
    declareAndConfirmAttack(players[1], bear, players[0]);

    Server_Card *offer = lastStackCard(players[0]);
    ASSERT_NE(offer, nullptr);
    GameEventStorage resGes;
    ASSERT_EQ(resolve(players[0], offer, resGes), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), tableBeforeP1 + 1);

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), tableBeforeP1);
    EXPECT_EQ(libraryIds(players[1]), beforeP1);
}

TEST_F(DigDefinedPlayerTest, DigTriggeredCardControllerOnTapTriggerDigsAndUndoes)
{
    startGame(2);
    put(players[0], "Test Tap Trigger Dig");
    Server_Card *bear = put(players[1], "Test Bear");
    putTop(players[1], "Test Bear");
    putTop(players[1], "Test Forest");
    const QList<int> beforeP1 = libraryIds(players[1]);
    const int handBeforeP1 = zone(players[1], ZoneNames::HAND)->getCards().size();

    GameCommand tapCmd;
    auto *attr = tapCmd.MutableExtension(Command_SetCardAttr::ext);
    attr->set_zone(ZoneNames::TABLE);
    attr->set_card_id(bear->getId());
    attr->set_attribute(AttrTapped);
    attr->set_attr_value("1");
    ResponseContainer rc(0);
    GameEventStorage tapGes;
    ASSERT_EQ(players[1]->processGameCommand(tapCmd, rc, tapGes), Response::RespOk);
    tapGes.sendToGame(game);

    Server_Card *offer = lastStackCard(players[0]);
    ASSERT_NE(offer, nullptr);
    GameEventStorage resGes;
    ASSERT_EQ(resolve(players[0], offer, resGes), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());

    GameEventStorage ansGes;
    ASSERT_EQ(answer(players[1], game->getPendingResolve()->promptId, 0, ansGes), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), handBeforeP1 + 1);
    EXPECT_EQ(libraryIds(players[1]).last(), beforeP1[1]);

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(libraryIds(players[1]), beforeP1);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), handBeforeP1);
}

TEST_F(DigDefinedPlayerTest, RepeatEachRememberedPlayerAndRememberedControllerOnDigUntil)
{
    startGame(3);
    put(players[1], "Test Bear");
    put(players[2], "Test Bear");
    for (int i = 1; i <= 2; ++i) {
        putTop(players[i], "Test Forest");
        putTop(players[i], "Test Bear");
    }
    const QList<int> beforeP1 = libraryIds(players[1]);
    const QList<int> beforeP2 = libraryIds(players[2]);

    Server_Card *spell1 = put(players[0], "Test Repeat Opponents DigUntil", ZoneNames::STACK);
    GameEventStorage ges1;
    ASSERT_EQ(resolve(players[0], spell1, ges1), Response::RespOk);
    EXPECT_EQ(libraryIds(players[1]).size(), beforeP1.size() - 1);
    EXPECT_EQ(libraryIds(players[2]).size(), beforeP2.size() - 1);

    GameEventStorage undo1;
    ASSERT_EQ(undoResolve(players[0], undo1), Response::RespOk);
    EXPECT_EQ(libraryIds(players[1]), beforeP1);
    EXPECT_EQ(libraryIds(players[2]), beforeP2);

    Server_Card *spell2 = put(players[0], "Test Repeat Cards DigUntil", ZoneNames::STACK);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], spell2, ges2), Response::RespOk);
    EXPECT_EQ(libraryIds(players[1]).size(), beforeP1.size() - 1);
    EXPECT_EQ(libraryIds(players[2]).size(), beforeP2.size() - 1);

    GameEventStorage undo2;
    ASSERT_EQ(undoResolve(players[0], undo2), Response::RespOk);
    EXPECT_EQ(libraryIds(players[1]), beforeP1);
    EXPECT_EQ(libraryIds(players[2]), beforeP2);
}

TEST_F(DigDefinedPlayerTest, ChainedTargetedPlayerOnDigUntilAndDigAndMultiPlayerTurnOrder)
{
    startGame(3);
    for (int i = 0; i < 3; ++i) {
        putTop(players[i], "Test Bear");
        putTop(players[i], "Test Forest");
    }
    const QList<int> beforeP1 = libraryIds(players[1]);
    const QList<int> beforeP2 = libraryIds(players[2]);

    // Chained Targeted on DigUntil.
    Server_Card *untilSpell = put(players[0], "Test Targeted DigUntil", ZoneNames::STACK);
    pointArrowToPlayer(players[0], untilSpell, players[1]);
    {
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], untilSpell, ges), Response::RespOk);
    }
    EXPECT_EQ(libraryIds(players[1]).size(), beforeP1.size() - 1);
    {
        GameEventStorage undoGes;
        ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
        EXPECT_EQ(libraryIds(players[1]), beforeP1);
    }

    // Chained Targeted on Dig.
    Server_Card *digSpell = put(players[0], "Test Targeted Dig", ZoneNames::STACK);
    pointArrowToPlayer(players[0], digSpell, players[1]);
    {
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], digSpell, ges), Response::RespOk);
    }
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    {
        GameEventStorage ans;
        ASSERT_EQ(answer(players[1], game->getPendingResolve()->promptId, 0, ans), Response::RespOk);
    }
    EXPECT_EQ(libraryIds(players[1]).size(), beforeP1.size() - 1);
    {
        GameEventStorage undoGes;
        ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
        EXPECT_EQ(libraryIds(players[1]), beforeP1);
    }

    // Multi-player Dig in APNAP seat order when players[2] is active.
    nextTurn(players[0]);
    nextTurn(players[1]); // active player is now players[2]; opponents of players[0] are players[2], then players[1]
    Server_Card *oppSpell = put(players[0], "Test Opponents Dig", ZoneNames::STACK);
    {
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], oppSpell, ges), Response::RespOk);
    }
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[2]->getPlayerId());
    {
        GameEventStorage ans;
        ASSERT_EQ(answer(players[2], game->getPendingResolve()->promptId, 0, ans), Response::RespOk);
    }
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    {
        GameEventStorage ans;
        ASSERT_EQ(answer(players[1], game->getPendingResolve()->promptId, 0, ans), Response::RespOk);
    }
    EXPECT_EQ(libraryIds(players[1]).size(), beforeP1.size() - 1);
    EXPECT_EQ(libraryIds(players[2]).size(), beforeP2.size() - 1);
    {
        GameEventStorage undoGes;
        ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
        EXPECT_EQ(libraryIds(players[1]), beforeP1);
        EXPECT_EQ(libraryIds(players[2]), beforeP2);
    }
}

TEST_F(DigDefinedPlayerTest, EmptyOrMissingPlayerRefusesManuallyAndRecordsGap)
{
    startGame(2);
    // Unattached Aura: EnchantedController resolves to nobody -> refuse manually and record gap.
    Server_Card *auraUntil = put(players[0], "Test Aura DigUntil");
    const QList<int> beforeP0Until = libraryIds(players[0]);
    const QList<int> beforeP1 = libraryIds(players[1]);
    {
        GameEventStorage actGes;
        ASSERT_EQ(activate(players[0], auraUntil, actGes), Response::RespOk);
        Server_Card *offer = lastStackCard(players[0]);
        ASSERT_NE(offer, nullptr);
        GameEventStorage resGes;
        EXPECT_NE(resolve(players[0], offer, resGes), Response::RespOk);
        EXPECT_FALSE(game->gapRecorder().empty());
        EXPECT_EQ(libraryIds(players[0]), beforeP0Until);
        EXPECT_EQ(libraryIds(players[1]), beforeP1);
    }

    Server_Card *auraDig = put(players[0], "Test Aura Dig");
    const QList<int> beforeP0Dig = libraryIds(players[0]);
    {
        GameEventStorage actGes;
        ASSERT_EQ(activate(players[0], auraDig, actGes), Response::RespOk);
        Server_Card *offer = lastStackCard(players[0]);
        ASSERT_NE(offer, nullptr);
        GameEventStorage resGes;
        EXPECT_NE(resolve(players[0], offer, resGes), Response::RespOk);
        EXPECT_EQ(libraryIds(players[0]), beforeP0Dig);
        EXPECT_EQ(libraryIds(players[1]), beforeP1);
    }
}

TEST_F(DigDefinedPlayerTest, AutomationOffDoesNotResolve)
{
    startGame(2, false, false);
    Server_Card *spell = put(players[0], "Test Opponents Dig", ZoneNames::STACK);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespFunctionNotAllowed);
}

} // namespace
