/** @file train_t5b_trig_spell_params_ability_cast_test.cpp
 *  @brief AbilityCast shape filters, end to end: `TargetsValid$` / `IsSingleTarget$` judged when a target arrow is
 *         drawn from the activated ability, `HasXManaCost$` from the ability's cost, and `ValidSAonCard$` against the
 *         controller of the card the ability is on. Scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_granted_abilities.h"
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
#include <libcockatrice/protocol/pb/game_commands.pb.h>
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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"rock", "Name:Test Rock\nManaCost:1\nTypes:Artifact\n"},
    // An activated ability with one target, one with none, one with {X} and one whose chain takes two.
    {"pinger", "Name:Test Pinger\nManaCost:1\nTypes:Creature Wizard\nPT:1/1\n"
               "A:AB$ Tap | Cost$ 1 | ValidTgts$ Creature\n"},
    {"drawer", "Name:Test Drawer\nManaCost:1\nTypes:Artifact\nA:AB$ Draw | Cost$ 1 | NumCards$ 1\n"},
    {"xmage", "Name:Test X Mage\nManaCost:1\nTypes:Creature Wizard\nPT:1/1\n"
              "A:AB$ Draw | Cost$ X | NumCards$ 1\n"},
    {"twoprong", "Name:Test Two Prong\nManaCost:1\nTypes:Creature Wizard\nPT:1/1\n"
                 "A:AB$ Tap | Cost$ 1 | ValidTgts$ Creature | SubAbility$ DBAgain\n"
                 "SVar:DBAgain:DB$ Tap | ValidTgts$ Creature\n"},
    // Watchers.
    {"watch_targets", "Name:Test Watch Targets\nManaCost:1\nTypes:Artifact\n"
                      "T:Mode$ AbilityCast | ValidActivatingPlayer$ You | ValidSA$ SpellAbility.!ManaAbility | "
                      "TargetsValid$ Creature | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                      "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"watch_single", "Name:Test Watch Single\nManaCost:1\nTypes:Artifact\n"
                     "T:Mode$ AbilityCast | ValidActivatingPlayer$ You | ValidSA$ SpellAbility.!ManaAbility | "
                     "IsSingleTarget$ True | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                     "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"watch_x", "Name:Test Watch X\nManaCost:1\nTypes:Artifact\n"
                "T:Mode$ AbilityCast | ValidActivatingPlayer$ You | ValidSA$ SpellAbility.!ManaAbility | "
                "HasXManaCost$ True | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    // `You` in ValidSAonCard$ is the controller of the card the ability is on, not the watcher's controller.
    {"watch_card_you", "Name:Test Watch Card You\nManaCost:1\nTypes:Artifact\n"
                       "T:Mode$ AbilityCast | ValidActivatingPlayer$ Opponent | "
                       "ValidSA$ SpellAbility.!ManaAbility | ValidSAonCard$ Activated.YouCtrl | "
                       "TriggerZones$ Battlefield | Execute$ TrigLife\n"
                       "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"watch_card_opp", "Name:Test Watch Card Opp\nManaCost:1\nTypes:Artifact\n"
                       "T:Mode$ AbilityCast | ValidActivatingPlayer$ Opponent | "
                       "ValidSA$ SpellAbility.!ManaAbility | ValidSAonCard$ Activated.OppCtrl | "
                       "TriggerZones$ Battlefield | Execute$ TrigLife\n"
                       "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    // Grants a tap-cost activated ability to creatures.
    {"grantor", "Name:Test Grantor\nManaCost:1\nTypes:Artifact\n"
                "S:Mode$ Continuous | Affected$ Creature | AddAbility$ GrantTap\n"
                "SVar:GrantTap:AB$ Tap | Cost$ T | ValidTgts$ Creature\n"},
    {"watch_grant_notap", "Name:Test Watch Granted NoTap\nManaCost:1\nTypes:Artifact\n"
                          "T:Mode$ AbilityCast | ValidActivatingPlayer$ You | ValidSA$ Activated.!hasTapCost | "
                          "TargetsValid$ Creature | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                          "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Rock", "Test Pinger", "Test Drawer", "Test X Mage", "Test Two Prong",
                             "Test Watch Targets", "Test Watch Single", "Test Watch X", "Test Watch Card You",
                             "Test Watch Card Opp", "Test Grantor", "Test Watch Granted NoTap"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TrigAbilityCastServerTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    ResponseContainer rc{0};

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
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library or hand to @p to.
    static Server_Card *place(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int index = 0; index < cards.size(); ++index) {
                if (cards[index]->getName() != name || from == to) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(index); // hidden zones address a card by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *card : zone(player, to)->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// Activates the first activated ability of @p source (the cost is not paid).
    Response::ResponseCode activate(Server_Player *player, Server_Card *source)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
        cmd->set_card_id(source->getId());
        cmd->set_ability_index(0);
        return send(player, command);
    }

    /// Activates the granted ability @p key on @p receiver (the cost is not paid).
    Response::ResponseCode activateKey(Server_Player *player, Server_Card *receiver, const QString &key)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
        cmd->set_card_id(receiver->getId());
        cmd->set_ability_key(key.toStdString());
        return send(player, command);
    }

    /// The ability token @p source put on @p player's stack.
    static Server_Card *tokenOf(Server_Player *player, Server_Card *source)
    {
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedAbility() && card->getOfferedTriggerSource() == source) {
                return card;
            }
        }
        return nullptr;
    }

    Response::ResponseCode arrow(Server_Player *from, Server_Card *source, Server_Player *to, Server_Card *target)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(from->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(source->getId());
        cmd->set_target_player_id(to->getPlayerId());
        if (target) {
            cmd->set_target_zone(ZoneNames::TABLE);
            cmd->set_target_card_id(target->getId());
        }
        return send(from, command);
    }

    /// Offered triggers on @p player's stack whose source is called @p name.
    static int offers(Server_Player *player, const QString &name)
    {
        int count = 0;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger() && !card->isOfferedAbility() && card->getName() == name) {
                ++count;
            }
        }
        return count;
    }
};

} // namespace

TEST_F(TrigAbilityCastServerTest, TargetsValidIsJudgedWhenTheArrowIsDrawn)
{
    startGame();
    Server_Player *p = players[0];
    place(p, "Test Watch Targets");
    Server_Card *pinger = place(p, "Test Pinger");
    Server_Card *bear = place(p, "Test Bear");
    Server_Card *rock = place(p, "Test Rock");
    ASSERT_NE(pinger, nullptr);
    ASSERT_EQ(activate(p, pinger), Response::RespOk);
    Server_Card *token = tokenOf(p, pinger);
    ASSERT_NE(token, nullptr);
    EXPECT_EQ(offers(p, "Test Watch Targets"), 0) << "activating it is not targeting";
    ASSERT_EQ(arrow(p, token, p, bear), Response::RespOk);
    EXPECT_EQ(offers(p, "Test Watch Targets"), 1) << "the ability targets a creature";
    // A second arrow that does not match adds no second offer (once per ability).
    ASSERT_EQ(arrow(p, token, p, rock), Response::RespOk);
    EXPECT_EQ(offers(p, "Test Watch Targets"), 1) << "an earlier matching target already offered it";
}

TEST_F(TrigAbilityCastServerTest, TargetsValidDoesNotOfferForANonMatchingTarget)
{
    startGame();
    Server_Player *p = players[0];
    place(p, "Test Watch Targets");
    Server_Card *pinger = place(p, "Test Pinger");
    Server_Card *rock = place(p, "Test Rock");
    ASSERT_NE(pinger, nullptr);
    ASSERT_EQ(activate(p, pinger), Response::RespOk);
    Server_Card *token = tokenOf(p, pinger);
    ASSERT_NE(token, nullptr);
    ASSERT_EQ(arrow(p, token, p, rock), Response::RespOk);
    EXPECT_EQ(offers(p, "Test Watch Targets"), 0) << "an artifact is not a creature";
}

TEST_F(TrigAbilityCastServerTest, IsSingleTargetNeedsAnAbilityThatTakesOne)
{
    startGame();
    Server_Player *p = players[0];
    place(p, "Test Watch Single");
    Server_Card *pinger = place(p, "Test Pinger");
    Server_Card *bear = place(p, "Test Bear");
    ASSERT_NE(pinger, nullptr);
    ASSERT_EQ(activate(p, pinger), Response::RespOk);
    Server_Card *token = tokenOf(p, pinger);
    ASSERT_NE(token, nullptr);
    ASSERT_EQ(arrow(p, token, p, bear), Response::RespOk);
    EXPECT_EQ(offers(p, "Test Watch Single"), 1) << "one target, and the ability can take no other";

    // The same arrow from an ability whose chain takes two targets is not "single".
    Server_Card *two = place(p, "Test Two Prong");
    ASSERT_NE(two, nullptr);
    ASSERT_EQ(activate(p, two), Response::RespOk);
    Server_Card *twoToken = tokenOf(p, two);
    ASSERT_NE(twoToken, nullptr);
    ASSERT_EQ(arrow(p, twoToken, p, bear), Response::RespOk);
    EXPECT_EQ(offers(p, "Test Watch Single"), 1) << "a second targeted step may still come";
}

TEST_F(TrigAbilityCastServerTest, HasXManaCostReadsTheAbilitiesCost)
{
    startGame();
    Server_Player *p = players[0];
    place(p, "Test Watch X");
    Server_Card *drawer = place(p, "Test Drawer");
    Server_Card *mage = place(p, "Test X Mage");
    ASSERT_NE(drawer, nullptr);
    ASSERT_NE(mage, nullptr);
    ASSERT_EQ(activate(p, drawer), Response::RespOk);
    EXPECT_EQ(offers(p, "Test Watch X"), 0) << "no {X} in the draw ability's cost";
    ASSERT_EQ(activate(p, mage), Response::RespOk);
    EXPECT_EQ(offers(p, "Test Watch X"), 1) << "{X} in the activation cost";
}

TEST_F(TrigAbilityCastServerTest, GrantedAbilitiesAreReadFromTheGrantorFace)
{
    startGame();
    Server_Player *p = players[0];
    place(p, "Test Watch Granted NoTap");
    ASSERT_NE(place(p, "Test Grantor"), nullptr);
    Server_Card *bear = place(p, "Test Bear");
    Server_Card *target = place(p, "Test Bear");
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(target, nullptr);
    // '{T}: tap target creature' granted by another card: the kinds come from the grantor's SVar, not the host face.
    QString key;
    for (const GrantedActivatedAbility &granted : grantedAbilitiesOf(game, server.library, bear)) {
        if (granted.svar == QLatin1String("GrantTap")) {
            key = granted.key;
        }
    }
    ASSERT_FALSE(key.isEmpty());
    ASSERT_EQ(activateKey(p, bear, key), Response::RespOk);
    Server_Card *token = tokenOf(p, bear);
    ASSERT_NE(token, nullptr);
    ASSERT_EQ(arrow(p, token, p, target), Response::RespOk);
    EXPECT_EQ(offers(p, "Test Watch Granted NoTap"), 0) << "the granted ability has a tap cost";
}

TEST_F(TrigAbilityCastServerTest, ValidSAonCardIsTheCardsController)
{
    startGame();
    // Player 1 activates an ability of their own artifact; player 0's watchers judge `You` there as that card's
    // controller, which is the activator.
    place(players[0], "Test Watch Card You");
    place(players[0], "Test Watch Card Opp");
    Server_Card *pinger = place(players[1], "Test Pinger");
    ASSERT_NE(pinger, nullptr);
    ASSERT_EQ(activate(players[1], pinger), Response::RespOk);
    EXPECT_EQ(offers(players[0], "Test Watch Card You"), 1) << "the activator controls the card";
    EXPECT_EQ(offers(players[0], "Test Watch Card Opp"), 0);
}
