/** @file delayed_targeted_exile_test.cpp
 *  @brief `RememberObjects$ Targeted.<filter>` and the delayed exile of a remembered permanent.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat_restrictions.h"
#include "game/server_counter.h"
#include "game/server_effect_statics.h"
#include "game/server_game.h"
#include "game/server_keyword_statics.h"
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
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/effects/effect_static.h>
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
    // The Beamtown Bullies' ability chain, as a sorcery.
    {"test rowdies",
     "Name:Test Rowdies\nManaCost:1 B R G\nTypes:Sorcery\n"
     "A:SP$ TargetOnly | ValidTgts$ Player.Opponent+Active | SubAbility$ DBChangeZone\n"
     "SVar:DBChangeZone:DB$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | DefinedPlayer$ ParentTarget | "
     "ValidTgts$ Creature.nonLegendary+YouOwn | GainControl$ ParentTarget | SubAbility$ DBAnimate\n"
     "SVar:DBAnimate:DB$ Animate | Keywords$ Haste | Defined$ Targeted | Duration$ Permanent | SubAbility$ DBGoad\n"
     "SVar:DBGoad:DB$ Goad | Defined$ Targeted | SubAbility$ DelTrig\n"
     "SVar:DelTrig:DB$ DelayedTrigger | RememberObjects$ Targeted.Creature | Mode$ Phase | Phase$ End of Turn | "
     "Execute$ TrigExile\n"
     "SVar:TrigExile:DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | Defined$ DelayTriggerRememberedLKI\n"},
    {"test bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Rowdies", "Test Rowdies"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 8; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DelayedTargetedExileTest : public ::testing::Test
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
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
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

int offersOn(Server_Player *player)
{
    int n = 0;
    for (const Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
        n += card->isOfferedTrigger() ? 1 : 0;
    }
    return n;
}

Server_Card *firstOffer(Server_Player *player)
{
    for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
        if (card->isOfferedTrigger()) {
            return card;
        }
    }
    return nullptr;
}

/// Player B (not the active player) gives the active player A the bear in B's graveyard.
class DelayedTargetedExileChain : public DelayedTargetedExileTest
{
protected:
    Server_Card *bear = nullptr;

    void reanimate()
    {
        startGame();
        bear = put(players[1], "Test Bear", ZoneNames::GRAVE);
        Server_Card *spell = put(players[1], "Test Rowdies", ZoneNames::STACK);
        ASSERT_EQ(arrow(players[1], spell, players[0]), Response::RespOk);
        ASSERT_EQ(arrow(players[1], spell, bear), Response::RespOk);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[1], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
        ASSERT_EQ(refusalOf(ges), QString());
        ASSERT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
        ASSERT_EQ(game->getEffectStatics().size(), 1) << "the delayed trigger";
        bool haste = false;
        bool goaded = false;
        for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
            haste = haste || buff.addKeywords.contains("Haste");
            goaded = goaded || buff.goadedBy == players[1]->getPlayerId();
        }
        EXPECT_TRUE(haste);
        EXPECT_TRUE(goaded);
    }

    void resolveEndStepOffer()
    {
        game->setActivePhase(10);
        ASSERT_EQ(offersOn(players[1]), 1);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[1], firstOffer(players[1]), ges), Response::RespOk) << refusalOf(ges).toStdString();
        ASSERT_EQ(refusalOf(ges), QString());
    }

    static void move(Server_Player *player, Server_Card *card, Server_Player *toPlayer, const char *to)
    {
        CardToMove which;
        which.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, card->getZone(), {&which}, toPlayer->getZones().value(to), 0, 0),
                  Response::RespOk);
    }
};

TEST_F(DelayedTargetedExileChain, TheActivatedFormIsFullySupported)
{
    const rules::CardScript script = rules::CardScript::parse(
        "Name:Test Printed\n"
        "ManaCost:1 B R G\n"
        "Types:Legendary Creature Ogre Devil Warrior\n"
        "PT:4/4\n"
        "K:Vigilance\n"
        "K:Haste\n"
        "A:AB$ TargetOnly | Cost$ T | ValidTgts$ Player.Opponent+Active | SubAbility$ DBChangeZone\n"
        "SVar:DBChangeZone:DB$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | DefinedPlayer$ ParentTarget "
        "| ValidTgts$ Creature.nonLegendary+YouOwn | GainControl$ ParentTarget | SubAbility$ DBAnimate\n"
        "SVar:DBAnimate:DB$ Animate | Keywords$ Haste | Defined$ Targeted | Duration$ Permanent | SubAbility$ DBGoad\n"
        "SVar:DBGoad:DB$ Goad | Defined$ Targeted | SubAbility$ DelTrig\n"
        "SVar:DelTrig:DB$ DelayedTrigger | RememberObjects$ Targeted.Creature | Mode$ Phase | Phase$ End of Turn | "
        "Execute$ TrigExile\n"
        "SVar:TrigExile:DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | Defined$ "
        "DelayTriggerRememberedLKI\n");
    const rules::FaceSupport support = rules::checkSupport(script.faces.first());
    EXPECT_FALSE(support.vetoed);
    ASSERT_FALSE(support.abilities.isEmpty());
    for (const auto &ability : support.abilities) {
        EXPECT_TRUE(ability.reasons.isEmpty()) << ability.reasons.join(",").toStdString();
    }
}

TEST_F(DelayedTargetedExileChain, SupportedAndExiledToItsOwnerAtTheEndStep)
{
    const auto svars = server.library.find("test rowdies").script->faces.first().svars;
    const auto delayed = rules::DelayedTriggerSpec::parse(rules::ScriptAbility::parse(svars.value("DelTrig")), svars);
    EXPECT_TRUE(delayed.supported()) << delayed.reasons.join(",").toStdString();

    reanimate();
    resolveEndStepOffer();
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Bear"), 1);
}

TEST_F(DelayedTargetedExileChain, ACardThatLeftAndCameBackIsANewObject)
{
    reanimate();
    move(players[0], bear, players[1], ZoneNames::TABLE); // back to its owner: still the same object
    move(players[1], bear, players[1], ZoneNames::HAND);
    ASSERT_EQ(bear->getZone(), players[1]->getZones().value(ZoneNames::HAND));
    move(players[1], bear, players[1], ZoneNames::TABLE);
    resolveEndStepOffer();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Bear"), 0);
}

TEST_F(DelayedTargetedExileChain, AChangeOfControlKeepsTheSameObject)
{
    reanimate();
    move(players[0], bear, players[1], ZoneNames::TABLE);
    resolveEndStepOffer();
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Bear"), 1);
}

} // namespace
