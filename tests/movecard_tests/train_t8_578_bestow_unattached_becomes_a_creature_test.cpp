/** @file train_t8_578_bestow_unattached_becomes_a_creature_test.cpp
 *  @brief Bestow (CR 702.103f): a bestowed Aura that is not attached (host died, or was taken off) stays on the
 *         battlefield as a creature again, with its printed 1/1 body.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
#include "game/server_rules_capabilities.h"
#include "game/server_rules_support.h"
#include "game/server_sba.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_create_token.pb.h>
#include <libcockatrice/protocol/pb/event_destroy_card.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_move_card.pb.h>
#include <libcockatrice/protocol/pb/event_reveal_cards.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_card_support.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/spell_ability_selector.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng;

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
    void sendProtocolItem(const GameEventContainer &item) override
    {
        for (const GameEvent &event : item.event_list()) {
            seen.append(event);
        }
    }
    QList<GameEvent> seen; ///< every game event this client was sent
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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"mountain", "Name:Mountain\nTypes:Basic Land Mountain\n"},
    {"swamp", "Name:Swamp\nTypes:Basic Land Swamp\n"},
    {"eidolon",
     "Name:Test Eidolon\nManaCost:1 B\nTypes:Enchantment Creature Spirit\nPT:1/1\nK:Bestow:4 B\n"
     "K:Deathtouch\n"
     "S:Mode$ Continuous | AffectedDefined$ Enchanted | AddPower$ 1 | AddToughness$ 1 | AddKeyword$ Deathtouch | "
     "Description$ Enchanted creature gets +1/+1 and has deathtouch.\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"warden", "Name:Test Warden\nManaCost:2\nTypes:Artifact\n"
               "S:Mode$ ReduceCost | ValidCard$ Creature | Type$ Spell | Activator$ You | Amount$ 1\n"},
    {"herald", "Name:Test Herald\nManaCost:2\nTypes:Artifact\n"
               "S:Mode$ ReduceCost | ValidCard$ Aura | Type$ Spell | Activator$ You | Amount$ 1\n"},
    {"crypt", "Name:Test Crypt\nManaCost:2\nTypes:Artifact\n"
              "A:AB$ Mana | Cost$ T | Produced$ B | RestrictValid$ Spell.Creature\n"},
    {"blade", "Name:Test Blade\nManaCost:1\nTypes:Artifact Equipment\nK:Equip:2\n"},
    {"murder", "Name:Test Murder\nManaCost:1 B\nTypes:Sorcery\nA:SP$ Destroy | ValidTgts$ Creature\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Eidolon", "Test Eidolon", "Test Bear", "Test Bear", "Test Murder", "Test Warden",
                             "Test Herald", "Test Crypt", "Test Blade"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Mountain", "main");
        deck.addCard("Swamp", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class BestowUnattachedTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (int i = 0; i < 2; ++i) {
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
                          .maxPlayers = 2,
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
        for (int i = 0; i < 2; ++i) {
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
        game->setActivePhase(3); // FLASH-TIMING: first main phase, so sorcery-speed casts are allowed
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to @p to and returns it.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        if (qstrcmp(to, ZoneNames::STACK) == 0) {
            // A spell is cast from the hand (dash is for a hand cast only): draw it there first if it is in the
            // library.
            bool inHand = false;
            for (const Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
                inHand = inHand || card->getName() == name;
            }
            if (!inHand) {
                put(player, name, ZoneNames::HAND);
            }
        }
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

    static void move(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        CardToMove cardToMove;
        cardToMove.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, zone(player, from), {&cardToMove}, zone(player, to), 0, 0), Response::RespOk);
    }

    static Server_Counter *counter(Server_Player *player, const QString &name)
    {
        for (Server_Counter *c : player->getCounters()) {
            if (c->getName() == name) {
                return c;
            }
        }
        return nullptr;
    }

    static int pool(Server_Player *player, const QString &name)
    {
        const Server_Counter *c = counter(player, name);
        return c ? c->getCount() : -1;
    }

    static void setPool(Server_Player *player, const QString &name, int value)
    {
        Server_Counter *c = counter(player, name);
        ASSERT_NE(c, nullptr);
        ASSERT_TRUE(c->setCount(value) || c->getCount() == value);
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command, GameEventStorage &ges)
    {
        ResponseContainer rc(0);
        return player->processGameCommand(command, rc, ges);
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        const Response::ResponseCode code = send(player, command, ges);
        ges.sendToGame(game);
        return code;
    }

    /// Pays for @p spell from a pool of @p red red, @p black black and @p green generic-capable green mana; @p alt
    /// picks the alternative cost.
    Response_PayCost pay(Server_Player *player, const Server_Card *spell, bool alt, int red, int black = 0)
    {
        setPool(player, "r", red);
        setPool(player, "b", black);
        setPool(player, "g", 0);
        Command_PayCost cmd;
        cmd.set_card_id(spell->getId());
        cmd.set_alt_cost(alt);
        ResponseContainer rc(0);
        GameEventStorage ges;
        player->cmdPayCost(cmd, rc, ges);
        auto *response = dynamic_cast<Response_PayCost *>(rc.getResponseExtension());
        return response ? *response : Response_PayCost();
    }

    void attachTo(Server_Player *owner, Server_Card *aura, Server_Card *target)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_AttachCard::ext);
        cmd->set_start_zone(ZoneNames::TABLE);
        cmd->set_card_id(aura->getId());
        cmd->set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_target_card_id(target->getId());
        ASSERT_EQ(send(owner, command), Response::RespOk);
    }

    /// A bestowed Aura on @p host, as left by a resolved bestow cast.
    Server_Card *bestowOn(Server_Player *owner, Server_Card *host)
    {
        Server_Card *card = put(owner, "Test Eidolon");
        EXPECT_NE(card, nullptr);
        card->setBestowed(true);
        attachTo(owner, card, host);
        return card;
    }
};

TEST_F(BestowUnattachedTest, HostDyingLeavesTheEidolonAsACreature)
{
    startGame();
    Server_Card *host = put(players[1], "Test Bear");
    Server_Card *card = bestowOn(players[0], host);
    ASSERT_EQ(card->getParentCard(), host);
    EXPECT_TRUE(card->isBestowed());
    const rules::CardFace *aura = serverrules::faceOf(server.library, card);
    ASSERT_NE(aura, nullptr);
    EXPECT_TRUE(aura->types.contains(QStringLiteral("Aura")));

    move(players[1], host, ZoneNames::TABLE, ZoneNames::GRAVE);
    ASSERT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(card));
    EXPECT_EQ(card->getParentCard(), nullptr);
    EXPECT_FALSE(card->isBestowed());
    const rules::CardFace *face = serverrules::faceOf(server.library, card);
    ASSERT_NE(face, nullptr);
    EXPECT_TRUE(face->types.contains(QStringLiteral("Creature")));
    EXPECT_FALSE(face->types.contains(QStringLiteral("Aura")));
    EXPECT_EQ(face->pt, QStringLiteral("1/1"));
}

TEST_F(BestowUnattachedTest, AnUnbestowedBestowCardIsNeverReportedAsAnUnattachedAura)
{
    startGame();
    Server_Card *card = put(players[0], "Test Eidolon");
    ASSERT_NE(card, nullptr);
    EXPECT_FALSE(card->isBestowed());
    EXPECT_EQ(card->getParentCard(), nullptr);
    GameEventStorage ges;
    runAdvisorySbas(game, server.library, ges, false);
    ges.sendToGame(game);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(card));
}

TEST_F(BestowUnattachedTest, BestowedMarkLeftOnAnUnattachedPermanentEndsAndUndoRestoresIt)
{
    startGame();
    Server_Card *card = put(players[0], "Test Eidolon");
    ASSERT_NE(card, nullptr);
    card->setBestowed(true); // a stale mark: nothing is attached
    ASSERT_EQ(card->getParentCard(), nullptr);
    GameEventStorage ges;
    runAdvisorySbas(game, server.library, ges, false);
    ges.sendToGame(game);
    ASSERT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(card));
    EXPECT_FALSE(card->isBestowed());
    const rules::CardFace *face = serverrules::faceOf(server.library, card);
    ASSERT_NE(face, nullptr);
    EXPECT_TRUE(face->types.contains(QStringLiteral("Creature")));
    EXPECT_FALSE(face->types.contains(QStringLiteral("Aura")));

    GameCommand undo;
    undo.MutableExtension(Command_UndoResolve::ext);
    ASSERT_TRUE(game->hasResolveHistory());
    EXPECT_EQ(game->lastResolveRecord().spellName, QStringLiteral("State-based actions"));
    ASSERT_EQ(send(players[0], undo), Response::RespOk);
    EXPECT_TRUE(card->isBestowed());
    EXPECT_EQ(card->getParentCard(), nullptr);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(card));
    const rules::CardFace *restored = serverrules::faceOf(server.library, card);
    ASSERT_NE(restored, nullptr);
    EXPECT_TRUE(restored->types.contains(QStringLiteral("Aura")));
    EXPECT_FALSE(restored->types.contains(QStringLiteral("Creature")));
}

// Regression: undoing the equip of an unattached Equipment has no "beforeCard" and must still detach it.
TEST_F(BestowUnattachedTest, UndoingTheEquipOfAnUnattachedEquipmentDetachesIt)
{
    startGame();
    Server_Card *blade = put(players[0], "Test Blade");
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(blade, nullptr);
    ASSERT_NE(bear, nullptr);
    GameCommand activate;
    auto *act = activate.MutableExtension(Command_ActivateAbility::ext);
    act->set_card_id(blade->getId());
    act->set_ability_index(0);
    ASSERT_EQ(send(players[0], activate), Response::RespOk);
    Server_Card *token = zone(players[0], ZoneNames::STACK)->getCards().last();
    GameCommand arrow;
    auto *arr = arrow.MutableExtension(Command_CreateArrow::ext);
    arr->set_start_player_id(players[0]->getPlayerId());
    arr->set_start_zone(ZoneNames::STACK);
    arr->set_start_card_id(token->getId());
    arr->set_target_player_id(players[0]->getPlayerId());
    arr->set_target_zone(ZoneNames::TABLE);
    arr->set_target_card_id(bear->getId());
    ASSERT_EQ(send(players[0], arrow), Response::RespOk);
    GameCommand resolve;
    resolve.MutableExtension(Command_ResolveCard::ext)->set_card_id(token->getId());
    ASSERT_EQ(send(players[0], resolve), Response::RespOk);
    ASSERT_EQ(blade->getParentCard(), bear);

    GameCommand undo;
    undo.MutableExtension(Command_UndoResolve::ext);
    ASSERT_EQ(send(players[0], undo), Response::RespOk);
    EXPECT_EQ(blade->getParentCard(), nullptr);
    EXPECT_TRUE(bear->getAttachedCards().isEmpty());
}

} // namespace
