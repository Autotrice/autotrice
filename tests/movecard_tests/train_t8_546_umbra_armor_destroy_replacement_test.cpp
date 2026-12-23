// UMBRA-ARMOR (CR 702.88a): an Aura with umbra armor replaces the destruction of the permanent it enchants:
// all damage is removed from it and the Aura is destroyed instead. It is not regeneration (nothing taps and a
// "can't be regenerated" destruction still saves), sacrifice and zero toughness are not destruction, and two
// replacements for one destruction are the controller's choice, so the server refuses instead of picking.
// Made-up cards.

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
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
    {"umbra", "Name:Test Umbra\nManaCost:W\nTypes:Enchantment Aura\nK:Enchant:Creature\nK:Umbra armor\n"},
    {"umbra2", "Name:Test Umbra Two\nManaCost:W\nTypes:Enchantment Aura\nK:Enchant:Creature\nK:Umbra armor\n"},
    {"shield", "Name:Test Shield\nManaCost:G\nTypes:Instant\nA:SP$ Regenerate | ValidTgts$ Creature\n"},
    {"doom", "Name:Test Doom\nManaCost:1 B\nTypes:Instant\nA:SP$ Destroy | ValidTgts$ Creature\n"},
    {"doomnoregen",
     "Name:Test Doom Plain\nManaCost:1 B\nTypes:Instant\nA:SP$ Destroy | ValidTgts$ Creature | NoRegen$ True\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 3\n"},
    {"smallbolt",
     "Name:Test Small Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 2\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:3/3\n"},
    {"edict", "Name:Test Edict\nManaCost:1 B\nTypes:Sorcery\nA:SP$ Sacrifice | Defined$ You | SacValid$ Creature\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 4; ++i) {
        for (const auto &script : kScripts) {
            // The deck names the card, not the script key: "Name:..." is its first line.
            const QString text = QString::fromUtf8(script[1]);
            const QString name = text.mid(5, text.indexOf(QLatin1Char('\n')) - 5);
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class UmbraArmorTest : public ::testing::Test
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

    /// Puts @p auraName from @p player's library onto the battlefield and attaches it to @p host.
    Server_Card *attach(Server_Player *player, const QString &auraName, Server_Card *host)
    {
        Server_Card *aura = put(player, auraName, ZoneNames::TABLE);
        EXPECT_NE(aura, nullptr);
        if (aura && host) {
            aura->setParentCard(host);
        }
        return aura;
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

    /// Puts @p name on @p caster's stack, points it at @p target and resolves it.
    Response::ResponseCode
    castAt(Server_Player *caster, const QString &name, Server_ArrowTarget *target, GameEventStorage &ges)
    {
        Server_Card *spell = put(caster, name, ZoneNames::STACK);
        EXPECT_NE(spell, nullptr);
        if (!spell) {
            return Response::RespInvalidData;
        }
        EXPECT_EQ(arrow(caster, spell, target), Response::RespOk);
        return resolve(caster, spell, ges);
    }
};

TEST_F(UmbraArmorTest, LethalDamageDestroysTheAuraInsteadAndOneUndoRestoresBoth)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(attach(players[1], "Test Umbra", bear), nullptr);

    // Two damage first, so the undo of the save has something to bring back.
    GameEventStorage ges0;
    ASSERT_EQ(castAt(players[0], "Test Small Bolt", bear, ges0), Response::RespOk) << refusalOf(ges0).toStdString();
    ASSERT_EQ(bear->getDamage(), 2);

    GameEventStorage ges;
    ASSERT_EQ(castAt(players[0], "Test Bolt", bear, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(bear->getDamage(), 0) << "umbra armor removes all damage";
    EXPECT_FALSE(bear->getTapped()) << "it is not regeneration";
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Umbra"), 1);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(bear->getDamage(), 2);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Umbra"), 1);
    EXPECT_EQ(bear->getAttachedCards().size(), 1);
}

TEST_F(UmbraArmorTest, ADestroyEffectDestroysTheAuraInstead)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(attach(players[1], "Test Umbra", bear), nullptr);
    GameEventStorage ges;
    ASSERT_EQ(castAt(players[0], "Test Doom", bear, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Umbra"), 1);
}

TEST_F(UmbraArmorTest, NoRegenDestructionStillLetsTheAuraSave)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(attach(players[1], "Test Umbra", bear), nullptr);
    // A shield it may not use: "can't be regenerated" is not "can't be saved".
    GameEventStorage shieldGes;
    ASSERT_EQ(castAt(players[0], "Test Shield", bear, shieldGes), Response::RespOk)
        << refusalOf(shieldGes).toStdString();
    ASSERT_EQ(game->regenShieldsOf(1, bear->getId()), 1);
    GameEventStorage ges;
    ASSERT_EQ(castAt(players[0], "Test Doom Plain", bear, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Umbra"), 1);
    EXPECT_EQ(game->regenShieldsOf(1, bear->getId()), 1) << "the shield was not spent";
}

TEST_F(UmbraArmorTest, TwoUmbrasAreTheControllersChoiceSoTheResolveIsRefused)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(attach(players[1], "Test Umbra", bear), nullptr);
    ASSERT_NE(attach(players[1], "Test Umbra Two", bear), nullptr);
    GameEventStorage ges;
    EXPECT_NE(castAt(players[0], "Test Bolt", bear, ges), Response::RespOk);
    EXPECT_FALSE(refusalOf(ges).isEmpty());
    EXPECT_EQ(bear->getDamage(), 0) << "a refusal changes nothing";
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Umbra"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Umbra Two"), 1);
}

TEST_F(UmbraArmorTest, AnUmbraAndARegenerationShieldAreTheControllersChoiceSoTheResolveIsRefused)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(attach(players[1], "Test Umbra", bear), nullptr);
    GameEventStorage shieldGes;
    ASSERT_EQ(castAt(players[0], "Test Shield", bear, shieldGes), Response::RespOk)
        << refusalOf(shieldGes).toStdString();
    ASSERT_EQ(game->regenShieldsOf(1, bear->getId()), 1);
    GameEventStorage ges;
    EXPECT_NE(castAt(players[0], "Test Bolt", bear, ges), Response::RespOk);
    EXPECT_FALSE(refusalOf(ges).isEmpty());
    EXPECT_EQ(bear->getDamage(), 0) << "a refusal changes nothing";
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Umbra"), 1);
    EXPECT_EQ(game->regenShieldsOf(1, bear->getId()), 1);
}

TEST_F(UmbraArmorTest, OnlyTheEnchantedPermanentIsSaved)
{
    startGame();
    Server_Card *host = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *other = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(host, nullptr);
    ASSERT_NE(other, nullptr);
    ASSERT_NE(attach(players[1], "Test Umbra", host), nullptr);
    GameEventStorage ges;
    ASSERT_EQ(castAt(players[0], "Test Bolt", other, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Umbra"), 1);
}

TEST_F(UmbraArmorTest, ASacrificeIsNotDestructionSoTheAuraDoesNotSave)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(attach(players[0], "Test Umbra", bear), nullptr);
    Server_Card *edict = put(players[0], "Test Edict", ZoneNames::STACK);
    ASSERT_NE(edict, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], edict, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Bear"), 1);
}

} // namespace
