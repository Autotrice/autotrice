/** @file damage_amount_test.cpp
 *  @brief Tests for DAMAGE-AMOUNT: a permanent's `Event$ DamageDone | ReplaceWith$` line that doubles damage
 *         (Furnace of Rath, Charging Tuskodon) or prevents a literal N of it (Guardian Seraph), on effect and combat
 *         damage, and the lines refusing where the server doesn't apply them. Real Forge scripts via FORGE_CARDSFOLDER.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/effect_support.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_combat.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

class LowestRng : public RNG_Abstract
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
    {"anybolt", "Name:Test Any Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

const std::pair<const char *, const char *> kRealCards[] = {
    {"f/furnace_of_rath.txt", "furnaceofrath"},
    {"c/charging_tuskodon.txt", "chargingtuskodon"},
    {"g/guardian_seraph.txt", "guardianseraph"},
    {"a/anthem_of_rakdos.txt", "anthemofrakdos"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Any Bolt", "main");
        deck.addCard("Test Bear", "main");
        deck.addCard("Furnace of Rath", "main");
        deck.addCard("Charging Tuskodon", "main");
        deck.addCard("Guardian Seraph", "main");
        deck.addCard("Anthem of Rakdos", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DamageAmountTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    int realCardsLoaded = 0; ///< real Forge scripts read from FORGE_CARDSFOLDER (Linux CI has none)

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        for (const auto &[file, key] : kRealCards) {
            const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
            QFile f(folder + "/" + file); // the real Forge script, when the cardsfolder is set
            if (!folder.isEmpty() && f.open(QIODevice::ReadOnly)) {
                server.library.addScript(key, QString::fromUtf8(f.readAll()));
                ++realCardsLoaded;
            }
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

    void startGame()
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
                          .automateCardEffects = true};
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
    }

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_ArrowTarget *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        if (const auto *card = dynamic_cast<Server_Card *>(target)) {
            cmd.set_target_player_id(card->getZone()->getPlayer()->getPlayerId());
            cmd.set_target_zone(card->getZone()->getName().toStdString());
            cmd.set_target_card_id(card->getId());
        } else {
            cmd.set_target_player_id(dynamic_cast<Server_Player *>(target)->getPlayerId());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static int count(Server_Player *player, const char *zone, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(zone)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static bool hasNotice(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == type) {
                return true;
            }
        }
        return false;
    }

    static QString refusalOf(const GameEventStorage &ges)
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

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

} // namespace

TEST_F(DamageAmountTest, FurnaceOfRathDoublesABoltOnAPlayerAndUndoRestores)
{
    if (realCardsLoaded < int(std::size(kRealCards))) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    put(players[2], "Furnace of Rath", ZoneNames::TABLE);
    Server_Card *bolt = put(players[0], "Test Any Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], bolt, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], bolt, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[1]), 34); // 3 doubled
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40);
}

TEST_F(DamageAmountTest, FurnaceOfRathDoublesABoltOnACreature)
{
    if (realCardsLoaded < int(std::size(kRealCards))) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    put(players[1], "Furnace of Rath", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    bear->setPT("9/9");
    Server_Card *bolt = put(players[0], "Test Any Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], bolt, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], bolt, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(bear->getDamage(), 6);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(bear->getDamage(), 0);
}

TEST_F(DamageAmountTest, GuardianSeraphPreventsOneOfAnOpponentsDamageOnlyToItsController)
{
    if (realCardsLoaded < int(std::size(kRealCards))) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    put(players[1], "Guardian Seraph", ZoneNames::TABLE);
    Server_Card *bolt = put(players[0], "Test Any Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], bolt, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], bolt, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[1]), 38); // 3 damage, 1 prevented
    EXPECT_TRUE(hasNotice(ges, Event_GameLogNotice::DAMAGE_PREVENTED));

    // The third player is not "you": the line doesn't touch damage to him.
    Server_Card *second = put(players[0], "Test Any Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], second, players[2]), Response::RespOk);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], second, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    EXPECT_EQ(life(players[2]), 37);
}

TEST_F(DamageAmountTest, PreventionComesOffBeforeTheDoubling)
{
    if (realCardsLoaded < int(std::size(kRealCards))) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    put(players[1], "Guardian Seraph", ZoneNames::TABLE);
    put(players[2], "Furnace of Rath", ZoneNames::TABLE);
    Server_Card *bolt = put(players[0], "Test Any Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], bolt, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], bolt, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[1]), 36); // (3 - 1) * 2
}

TEST_F(DamageAmountTest, ChargingTuskodonDoublesItsCombatDamageToAPlayer)
{
    if (realCardsLoaded < int(std::size(kRealCards))) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Card *tusk = put(players[0], "Charging Tuskodon", ZoneNames::TABLE);
    tusk->setPT("4/4");
    game->setActivePhase(5);
    Command_DeclareAttacker attack;
    attack.set_card_id(tusk->getId());
    attack.set_defender_player_id(1);
    attack.set_defender_card_id(-1);
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdDeclareAttacker(attack, rc, ges), Response::RespOk);
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::ATTACKERS);
        ASSERT_EQ(players[0]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
    }
    game->setActivePhase(6);
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::BLOCKERS);
        ASSERT_EQ(players[1]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
    }
    GameEventStorage dealt;
    {
        ResponseContainer rc(0);
        Command_DealCombatDamage deal;
        ASSERT_EQ(players[0]->cmdDealCombatDamage(deal, rc, dealt), Response::RespOk);
    }
    EXPECT_EQ(life(players[1]), 32); // 4 doubled
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40);
}

TEST_F(DamageAmountTest, TheLineStillBlocksCallersThatDontApplyIt)
{
    if (realCardsLoaded < int(std::size(kRealCards))) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Card *furnace = put(players[1], "Furnace of Rath", ZoneNames::TABLE);
    const QList<Server_Player *> all{players[0], players[1], players[2]};
    const auto &library = server.library;
    EXPECT_EQ(effectsupport::blockingReplacer(library, all, rules::ReplacementSpec::DamageEvent, nullptr, {}, {}, true), furnace);
    EXPECT_EQ(effectsupport::blockingReplacer(library, all, rules::ReplacementSpec::DamageEvent, nullptr, {}, {}, true, true),
              nullptr);
}

TEST_F(DamageAmountTest, HellbentAnthemDoublesOnlyWhileItsControllersHandIsEmpty)
{
    if (realCardsLoaded < int(std::size(kRealCards))) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    put(players[0], "Anthem of Rakdos", ZoneNames::TABLE);
    put(players[0], "Test Bear", ZoneNames::HAND); // a card in hand: the Hellbent line is off
    Server_Card *bolt = put(players[0], "Test Any Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], bolt, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], bolt, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[1]), 37);

    Server_CardZone *hand = players[0]->getZones().value(ZoneNames::HAND);
    Server_CardZone *grave = players[0]->getZones().value(ZoneNames::GRAVE);
    while (!hand->getCards().isEmpty()) {
        CardToMove move;
        move.set_card_id(hand->getCards().first()->getId());
        GameEventStorage moveGes;
        ASSERT_EQ(players[0]->moveCard(moveGes, hand, {&move}, grave, 0, 0), Response::RespOk);
    }
    Server_Card *second = put(players[0], "Test Any Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], second, players[1]), Response::RespOk);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], second, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    EXPECT_EQ(life(players[1]), 31); // 3 doubled
}
