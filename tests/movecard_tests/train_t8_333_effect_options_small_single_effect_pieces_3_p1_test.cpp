/** @file train_t8_333_effect_options_small_single_effect_pieces_3_p1_test.cpp
 *  @brief t8-333: Effect options small single-effect pieces 3 part 1 (Pump, Play, Phases): a Pump's
 *         `CanBlockAny$ True` lifts the one-blocker limit for the turn.
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_play_permissions.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_combat_changed.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"ogre", "Name:Test Ogre\nManaCost:3 R\nTypes:Creature Ogre\nPT:3/3\n"},
    {"wall", "Name:Test Wall\nManaCost:1 W\nTypes:Creature Wall\nPT:0/5\n"},
    // A targeted Pump that lets the creature block any number of creatures. The P/T part keeps it a normal buff.
    {"stand_firm", "Name:Stand Firm\nManaCost:W\nTypes:Instant\n"
                   "A:SP$ Pump | ValidTgts$ Creature | CanBlockAny$ True | NumDef$ +1 | "
                   "SpellDescription$ Target creature gets +0/+1 and can block any number of creatures this turn.\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    // A targeted Pump granting a graveyard card a Flashback with its own price.
    {"grave_gift", "Name:Grave Gift\nManaCost:1 R\nTypes:Instant\n"
                   "A:SP$ Pump | ValidTgts$ Sorcery.YouCtrl | TgtZone$ Graveyard | PumpZone$ Graveyard | "
                   "KW$ Flashback:2 R G | SpellDescription$ Target sorcery card in your graveyard gains flashback "
                   "{2}{R}{G} until end of turn.\n"},
    {"recall", "Name:Test Recall\nManaCost:1 U\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Bear", "Test Ogre", "Test Wall", "Stand Firm", "Stand Firm",
                             "Grave Gift", "Test Recall"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 24; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

constexpr int kDeclareAttackers = 5;
constexpr int kDeclareBlockers = 6;

class TrainT8333EffectOptionsSmallSingleEffectPieces3P1Test : public ::testing::Test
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

    void startGame(bool automate = true)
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
                          .commanderRules = false,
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
        ASSERT_EQ(game->getActivePlayer(), 0);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to @p to.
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
                            // The server only knows P/T from the client's card database; tests set it.
                            static const QMap<QString, QString> pts = {
                                {"Test Bear", "2/2"}, {"Test Ogre", "3/3"}, {"Test Wall", "0/5"}};
                            moved->setPT(pts.value(name));
                            return moved;
                        }
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode arrow(Server_Player *player, Server_Card *spell, Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static Response::ResponseCode
    declare(Server_Player *player, const Server_Card *card, int defenderPlayer, GameEventStorage &ges)
    {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_defender_player_id(defenderPlayer);
        ResponseContainer rc(0);
        return player->cmdDeclareAttacker(cmd, rc, ges);
    }

    static Response::ResponseCode confirmAttackers(Server_Player *player, GameEventStorage &ges)
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(Command_ConfirmCombat::ATTACKERS);
        ResponseContainer rc(0);
        return player->cmdConfirmCombat(cmd, rc, ges);
    }

    static Response::ResponseCode
    block(Server_Player *player, const Server_Card *card, int attackerPlayer, int attackerCard, GameEventStorage &ges)
    {
        Command_DeclareBlocker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_attacker_player_id(attackerPlayer);
        cmd.set_attacker_card_id(attackerCard);
        ResponseContainer rc(0);
        return player->cmdDeclareBlocker(cmd, rc, ges);
    }

    /// Declares @p attackers (player 0) against player 1, confirms them and moves to declare blockers.
    void attackAndAdvance(const QList<Server_Card *> &attackers)
    {
        game->setActivePhase(kDeclareAttackers);
        for (Server_Card *card : attackers) {
            GameEventStorage ges;
            ASSERT_EQ(declare(players[0], card, 1, ges), Response::RespOk);
        }
        GameEventStorage ges;
        ASSERT_EQ(confirmAttackers(players[0], ges), Response::RespOk);
        game->setActivePhase(kDeclareBlockers);
        ASSERT_TRUE(game->getCombat().isActive());
    }

    /// Casts Stand Firm at @p creature and resolves it.
    void castStandFirm(Server_Card *creature)
    {
        Server_Card *spell = put(players[0], "Stand Firm", ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        ASSERT_EQ(arrow(players[0], spell, creature), Response::RespOk);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    }
};

TEST_F(TrainT8333EffectOptionsSmallSingleEffectPieces3P1Test, APumpWithoutCanBlockAnyKeepsTheOneBlockerLimit)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *ogre = put(players[0], "Test Ogre");
    Server_Card *wall = put(players[1], "Test Wall");
    attackAndAdvance({bear, ogre});
    GameEventStorage ges;
    EXPECT_EQ(block(players[1], wall, 0, bear->getId(), ges), Response::RespOk);
    block(players[1], wall, 0, ogre->getId(), ges);
    // A creature with one block moves it instead of taking a second attacker.
    EXPECT_EQ(game->getCombat().blockedAttackCount(1, wall->getId()), 1);
}

TEST_F(TrainT8333EffectOptionsSmallSingleEffectPieces3P1Test, PumpCanBlockAnyLetsOneBlockerTakeEveryAttacker)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *ogre = put(players[0], "Test Ogre");
    Server_Card *wall = put(players[1], "Test Wall");
    castStandFirm(wall);
    ASSERT_FALSE(game->getEotBuffs().isEmpty());
    attackAndAdvance({bear, ogre});
    GameEventStorage ges;
    EXPECT_EQ(block(players[1], wall, 0, bear->getId(), ges), Response::RespOk);
    EXPECT_EQ(block(players[1], wall, 0, ogre->getId(), ges), Response::RespOk);
    EXPECT_EQ(game->getCombat().blockedAttackCount(1, wall->getId()), 2);
}

TEST_F(TrainT8333EffectOptionsSmallSingleEffectPieces3P1Test, UndoingThePumpTakesTheLimitLiftBack)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *ogre = put(players[0], "Test Ogre");
    Server_Card *wall = put(players[1], "Test Wall");
    castStandFirm(wall);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    attackAndAdvance({bear, ogre});
    GameEventStorage ges;
    EXPECT_EQ(block(players[1], wall, 0, bear->getId(), ges), Response::RespOk);
    block(players[1], wall, 0, ogre->getId(), ges);
    EXPECT_EQ(game->getCombat().blockedAttackCount(1, wall->getId()), 1);
}

TEST_F(TrainT8333EffectOptionsSmallSingleEffectPieces3P1Test, ATargetedPumpGrantsCostedFlashbackInTheGraveyard)
{
    startGame();
    Server_Card *yard = put(players[0], "Test Recall", ZoneNames::GRAVE);
    ASSERT_NE(yard, nullptr);
    Server_Card *spell = put(players[0], "Grave Gift", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(arrow(players[0], spell, yard), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    bool found = false;
    for (const serverrules::PlayPermission &permission : game->getPlayBook().all()) {
        if (permission.cardId == yard->getId()) {
            found = true;
            EXPECT_EQ(permission.altManaCost, QStringLiteral("2 R G"));
            EXPECT_TRUE(permission.exileAfter);
        }
    }
    EXPECT_TRUE(found) << "the costed Flashback is offered from the graveyard";
}

TEST(TrainT8333EffectOptionsSupport, CostedFlashbackPumpTakesPlainManaOnly)
{
    auto pump = [](const char *line) { return rules::checkAbilityLink(rules::ScriptAbility::parse(line)); };
    const QString base = "SP$ Pump | ValidTgts$ Sorcery.YouCtrl | TgtZone$ Graveyard | PumpZone$ Graveyard | KW$ ";
    EXPECT_TRUE(pump((base + "Flashback:2 R G").toLatin1()).isEmpty());
    EXPECT_FALSE(pump((base + "Flashback:Sac<1/Creature>").toLatin1()).isEmpty());
}

} // namespace
