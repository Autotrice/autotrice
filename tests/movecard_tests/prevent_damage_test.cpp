/** @file prevent_damage_test.cpp
 *  @brief Tests for PreventDamage (REPL-S4): the shield as an end-of-turn buff, the resolver's damage stopped and
 *         partly stopped by it, the notice, the support check and undo. Made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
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
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// The `RNG_Abstract *rng` the server_remote library references comes from the grouped movecard test runner.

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
    {"ward", "Name:Test Ward\nManaCost:W\nTypes:Instant\nA:SP$ PreventDamage | ValidTgts$ Creature | Amount$ 2\n"},
    {"bigward",
     "Name:Test Big Ward\nManaCost:W\nTypes:Instant\nA:SP$ PreventDamage | ValidTgts$ Creature | Amount$ 5\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 3\n"},
    {"vampire", "Name:Test Vampire\nManaCost:2 B\nTypes:Creature Vampire\nPT:2/3\nK:Lifelink\n"},
    {"wall", "Name:Test Wall\nManaCost:1 W\nTypes:Creature Wall\nPT:0/4\nK:Defender\n"},
    {"anybolt", "Name:Test Any Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
    {"anyward", "Name:Test Any Ward\nManaCost:W\nTypes:Instant\nA:SP$ PreventDamage | ValidTgts$ Any | Amount$ 2\n"},
    {"youward", "Name:Test You Ward\nManaCost:W\nTypes:Instant\nA:SP$ PreventDamage | Defined$ You | Amount$ 2\n"},
    {"enchantward", "Name:Test Enchant Ward\nManaCost:W\nTypes:Enchantment Aura\nK:Enchant creature\n"
                    "A:AB$ PreventDamage | Cost$ 0 | Defined$ Enchanted | Amount$ 2\n"},
    {"equipward", "Name:Test Equip Ward\nManaCost:2\nTypes:Artifact Equipment\n"
                  "A:AB$ PreventDamage | Cost$ 0 | Defined$ Equipped | Amount$ 3\n"},
    {"randward",
     "Name:Test Random Ward\nManaCost:W\nTypes:Instant\nA:SP$ PreventDamage | Random$ True | CardChoices$ Creature | "
     "PlayerChoices$ Player | Amount$ 3\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Ward", "main");
        deck.addCard("Test Big Ward", "main");
        deck.addCard("Test Bolt", "main");
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Random Ward", "main");
        deck.addCard("Test Vampire", "main");
        deck.addCard("Test Wall", "main");
        deck.addCard("Test Any Bolt", "main");
        deck.addCard("Test Any Ward", "main");
        deck.addCard("Test You Ward", "main");
        deck.addCard("Test Enchant Ward", "main");
        deck.addCard("Test Equip Ward", "main");
        deck.addCard("Hold at Bay", "main");
        deck.addCard("Mending Hands", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class PreventDamageTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        for (const auto &[file, key] : {std::pair{"h/hold_at_bay.txt", "holdatbay"}, std::pair{"m/mending_hands.txt", "mendinghands"}}) {
            const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
            QFile f(folder + "/" + file); // the real Forge script, when the cardsfolder is set
            if (!folder.isEmpty() && f.open(QIODevice::ReadOnly)) {
                server.library.addScript(key, QString::fromUtf8(f.readAll()));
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
        keepAllOpeningHands(game);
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


TEST_F(PreventDamageTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ PreventDamage | ValidTgts$ Creature | Amount$ 3")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("AB$ PreventDamage | Cost$ T | Defined$ Self | Amount$ 1")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ PreventDamage | ValidTgts$ Creature | Amount$ All")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ PreventDamage | ValidTgts$ Any | Amount$ 1")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("AB$ PreventDamage | Cost$ T | ValidTgts$ Player | Amount$ 1")), QStringList{});
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ PreventDamage | ValidTgts$ Any | Defined$ Self | Amount$ 1")).isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ PreventDamage | ValidTgts$ Creature | Amount$ X")).isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse(
                                      "SP$ PreventDamage | ValidTgts$ Creature | Amount$ 1 | PreventionSubAbility$ Sub"))
                     .isEmpty());
}

TEST_F(PreventDamageTest, ShieldStopsPartOfABoltThenIsGone)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *ward = put(players[0], "Test Ward", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], ward, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], ward, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(game->preventShieldOf(1, bear->getId()), 2);

    Server_Card *bolt = put(players[0], "Test Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], bolt, bear), Response::RespOk);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], bolt, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    EXPECT_EQ(bear->getDamage(), 1);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(game->preventShieldOf(1, bear->getId()), 0);
    EXPECT_TRUE(hasNotice(ges2, Event_GameLogNotice::DAMAGE_PREVENTED));

    // Undoing the bolt takes the damage back and gives the shield back; the shield can then be undone itself.
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(bear->getDamage(), 0);
    EXPECT_EQ(game->preventShieldOf(1, bear->getId()), 2);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(game->preventShieldOf(1, bear->getId()), 0);
}

TEST_F(PreventDamageTest, BigShieldStopsTheWholeBoltAndKeepsTheRest)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *ward = put(players[0], "Test Big Ward", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], ward, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], ward, ges), Response::RespOk) << refusalOf(ges).toStdString();

    Server_Card *bolt = put(players[0], "Test Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], bolt, bear), Response::RespOk);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], bolt, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    EXPECT_EQ(bear->getDamage(), 0);
    EXPECT_EQ(game->preventShieldOf(1, bear->getId()), 2);
    EXPECT_TRUE(hasNotice(ges2, Event_GameLogNotice::DAMAGE_PREVENTED));

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(game->preventShieldOf(1, bear->getId()), 5);
}

TEST_F(PreventDamageTest, WithoutAShieldDamageIsDealt)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *bolt = put(players[0], "Test Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], bolt, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], bolt, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_FALSE(hasNotice(ges, Event_GameLogNotice::DAMAGE_PREVENTED));
}

TEST_F(PreventDamageTest, ShieldReducesCombatDamageAndLifelinkAndUndoRestores)
{
    startGame();
    Server_Card *vampire = put(players[0], "Test Vampire", ZoneNames::TABLE);
    Server_Card *wall = put(players[1], "Test Wall", ZoneNames::TABLE);
    vampire->setPT("2/3");
    wall->setPT("0/4");
    EndOfTurnBuff shield;
    shield.targetPlayerId = 1;
    shield.targetCardId = wall->getId();
    shield.preventAmount = 1;
    shield.sourceName = "Test Ward";
    game->addEotBuffs({shield});

    game->setActivePhase(5); // declare attackers
    Command_DeclareAttacker attack;
    attack.set_card_id(vampire->getId());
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
    game->setActivePhase(6); // declare blockers
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        Command_DeclareBlocker blockCmd;
        blockCmd.set_card_id(wall->getId());
        blockCmd.set_attacker_player_id(0);
        blockCmd.set_attacker_card_id(vampire->getId());
        ASSERT_EQ(players[1]->cmdDeclareBlocker(blockCmd, rc, ges), Response::RespOk);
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
    EXPECT_EQ(wall->getDamage(), 1);       // 2 damage, 1 prevented
    EXPECT_EQ(life(players[0]), 41);       // lifelink gains only what was dealt
    EXPECT_EQ(game->preventShieldOf(1, wall->getId()), 0);
    EXPECT_TRUE(hasNotice(dealt, Event_GameLogNotice::DAMAGE_PREVENTED));

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(wall->getDamage(), 0);
    EXPECT_EQ(life(players[0]), 40);
    EXPECT_EQ(game->preventShieldOf(1, wall->getId()), 1);
}

TEST_F(PreventDamageTest, DefinedYouShieldsTheCaster)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("AB$ PreventDamage | Cost$ T | Defined$ You | Amount$ 2")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("AB$ PreventDamage | Cost$ T | Defined$ Enchanted | Amount$ 2")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("AB$ PreventDamage | Cost$ T | Defined$ Equipped | Amount$ 2")),
              QStringList{});
    EXPECT_FALSE(
        checkAbilityLink(ScriptAbility::parse("SP$ PreventDamage | Defined$ You | Amount$ 1 | CombatDamage$ False"))
            .isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ PreventDamage | Defined$ Remembered | Amount$ 1")).isEmpty());
    startGame();
    Server_Card *ward = put(players[0], "Test You Ward", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], ward, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(game->preventShieldOf(0, -1), 2);
    EXPECT_EQ(game->preventShieldOf(1, -1), 0);
}

TEST_F(PreventDamageTest, DefinedEnchantedAndEquippedShieldAttachedHostAndRefuseUnattached)
{
    startGame();
    Server_Card *oppBear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *ownBear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *aura = put(players[0], "Test Enchant Ward", ZoneNames::TABLE);
    Server_Card *equip = put(players[0], "Test Equip Ward", ZoneNames::TABLE);

    const auto activateAndResolve = [&](Server_Card *source, GameEventStorage &ges) {
        Command_ActivateAbility cmd;
        cmd.set_card_id(source->getId());
        cmd.set_ability_index(0);
        ResponseContainer rc(0);
        EXPECT_EQ(players[0]->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
        Server_Card *token = players[0]->getZones().value(ZoneNames::STACK)->getCards().last();
        return resolve(players[0], token, ges);
    };

    // Unattached aura refuses.
    GameEventStorage unattached;
    EXPECT_NE(activateAndResolve(aura, unattached), Response::RespOk);
    EXPECT_FALSE(refusalOf(unattached).isEmpty());

    // Attached to opponent's creature: shields opponent's bear and undo removes it.
    {
        Command_AttachCard attach;
        attach.set_start_zone(ZoneNames::TABLE);
        attach.set_card_id(aura->getId());
        attach.set_target_player_id(players[1]->getPlayerId());
        attach.set_target_zone(ZoneNames::TABLE);
        attach.set_target_card_id(oppBear->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdAttachCard(attach, rc, ges), Response::RespOk);
    }
    GameEventStorage enchGes;
    ASSERT_EQ(activateAndResolve(aura, enchGes), Response::RespOk) << refusalOf(enchGes).toStdString();
    EXPECT_EQ(game->preventShieldOf(1, oppBear->getId()), 2);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(game->preventShieldOf(1, oppBear->getId()), 0);

    // Unattached equipment refuses, attached shields own bear and undo removes it.
    GameEventStorage unattachedEquip;
    EXPECT_NE(activateAndResolve(equip, unattachedEquip), Response::RespOk);
    {
        Command_AttachCard attach;
        attach.set_start_zone(ZoneNames::TABLE);
        attach.set_card_id(equip->getId());
        attach.set_target_player_id(players[0]->getPlayerId());
        attach.set_target_zone(ZoneNames::TABLE);
        attach.set_target_card_id(ownBear->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdAttachCard(attach, rc, ges), Response::RespOk);
    }
    GameEventStorage eqGes;
    ASSERT_EQ(activateAndResolve(equip, eqGes), Response::RespOk) << refusalOf(eqGes).toStdString();
    EXPECT_EQ(game->preventShieldOf(0, ownBear->getId()), 3);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(game->preventShieldOf(0, ownBear->getId()), 0);
}

TEST_F(PreventDamageTest, PlayerShieldStopsPartOfABoltThenIsGoneAndUndoRestores)
{
    startGame();
    Server_Card *ward = put(players[0], "Test Any Ward", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], ward, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], ward, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(game->preventShieldOf(1, -1), 2);

    Server_Card *bolt = put(players[0], "Test Any Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], bolt, players[1]), Response::RespOk);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], bolt, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    EXPECT_EQ(life(players[1]), 39); // 3 damage, 2 prevented
    EXPECT_EQ(game->preventShieldOf(1, -1), 0);
    EXPECT_TRUE(hasNotice(ges2, Event_GameLogNotice::DAMAGE_PREVENTED));

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(game->preventShieldOf(1, -1), 2);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(game->preventShieldOf(1, -1), 0);
}

TEST_F(PreventDamageTest, PlayerShieldSurvivesRecomputeAndStopsCombatDamage)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    bear->setPT("2/2");
    EndOfTurnBuff shield;
    shield.targetPlayerId = 1;
    shield.targetCardId = -1;
    shield.preventAmount = 1;
    shield.sourceName = "Test Any Ward";
    game->addEotBuffs({shield});
    GameEventStorage recompute;
    game->recomputeStatics(recompute);
    EXPECT_EQ(game->preventShieldOf(1, -1), 1); // not pruned for lack of a card

    game->setActivePhase(5);
    Command_DeclareAttacker attack;
    attack.set_card_id(bear->getId());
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
    EXPECT_EQ(life(players[1]), 39); // 2 damage, 1 prevented
    EXPECT_EQ(game->preventShieldOf(1, -1), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(game->preventShieldOf(1, -1), 1);
}

// Real Forge scripts that were blocked on valid:Player (PreventDamage | ValidTgts$ Any).
TEST_F(PreventDamageTest, RealHoldAtBayAndMendingHandsShieldAPlayerAndACreature)
{
    if (qEnvironmentVariable("FORGE_CARDSFOLDER").isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *hold = put(players[0], "Hold at Bay", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], hold, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], hold, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(game->preventShieldOf(1, -1), 7);
    Server_Card *mend = put(players[0], "Mending Hands", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], mend, bear), Response::RespOk);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], mend, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    EXPECT_EQ(game->preventShieldOf(1, bear->getId()), 4);
    EXPECT_EQ(game->preventShieldOf(1, -1), 7);
}

TEST_F(PreventDamageTest, RandomRecipientShieldsACreatureOrAPlayerAndUndoes)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *ward = put(players[0], "Test Random Ward", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], ward, ges), Response::RespOk) << refusalOf(ges).toStdString();
    // The test RNG takes the first candidate: the creature comes before the players.
    EXPECT_EQ(game->preventShieldOf(players[1]->getPlayerId(), bear->getId()), 3);
    EXPECT_EQ(game->preventShieldOf(players[0]->getPlayerId(), -1), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(game->preventShieldOf(players[1]->getPlayerId(), bear->getId()), 0);
}

TEST_F(PreventDamageTest, RandomRecipientFallsToAPlayerWithNoCreature)
{
    startGame();
    Server_Card *ward = put(players[0], "Test Random Ward", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], ward, ges), Response::RespOk) << refusalOf(ges).toStdString();
    int shielded = 0;
    for (Server_Player *p : players) {
        shielded += game->preventShieldOf(p->getPlayerId(), -1);
    }
    EXPECT_EQ(shielded, 3);
}

TEST_F(PreventDamageTest, RandomRecipientSupportIsExact)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "SP$ PreventDamage | Random$ True | CardChoices$ Creature | PlayerChoices$ Player | Amount$ 3")),
              QStringList{});
    EXPECT_FALSE(
        checkAbilityLink(ScriptAbility::parse("SP$ PreventDamage | Random$ True | CardChoices$ Creature | Amount$ 3"))
            .isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse(
                                      "SP$ PreventDamage | CardChoices$ Creature | PlayerChoices$ Player | Amount$ 3"))
                     .isEmpty());
}

} // namespace
