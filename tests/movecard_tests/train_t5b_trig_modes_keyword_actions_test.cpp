/**
 * @file train_t5b_trig_modes_keyword_actions_test.cpp
 * @brief The keyword-action trigger modes (T5b): a creature saddles a Mount (Saddled), a Mount becomes saddled
 *        (BecomesSaddled), a creature stations a Spacecraft (Stationed) and cards are devoured (Devoured). Made-up
 *        cards in Forge syntax.
 * @ingroup Tests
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
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library; the fixture points it at its test RNG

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

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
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
    // Saddled: the watcher is the creature that saddles or crews (ValidCrew$ Card.Self).
    {"saddler_watcher", "Name:Test Saddler Watcher\nManaCost:2\nTypes:Creature Human\nPT:2/2\n"
                        "T:Mode$ Saddled | ValidCrew$ Card.Self | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                        "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    // BecomesSaddled: the Mount itself watches, with FirstTimeSaddled$.
    {"mount_watcher", "Name:Test Mount Watcher\nManaCost:2 G\nTypes:Creature Horse Mount\nPT:3/3\nK:Saddle:2\n"
                      "T:Mode$ BecomesSaddled | ValidSaddled$ Card.Self | FirstTimeSaddled$ True | "
                      "TriggerZones$ Battlefield | Execute$ TrigLife\n"
                      "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"crew_rover", "Name:Test Crew Rover\nManaCost:2\nTypes:Artifact Vehicle\nPT:3/3\nK:Crew:1\n"},
    // Crewed: the watcher is the creature that crews (ValidCrew$ Card.Self).
    {"crewed_watcher", "Name:Test Crewed Watcher\nManaCost:2\nTypes:Creature Human\nPT:2/2\n"
                       "T:Mode$ Crewed | ValidCrew$ Card.Self | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                       "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    // Stationed: the Spacecraft watches, ValidCrew$ judges the stationing creature.
    {"station_watcher", "Name:Test Station Watcher\nManaCost:2\nTypes:Artifact Spacecraft\nK:Station\n"
                        "T:Mode$ Stationed | ValidCard$ Card.Self | ValidCrew$ Creature | TriggerZones$ Battlefield | "
                        "Execute$ TrigLife\n"
                        "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"station_human", "Name:Test Station Human\nManaCost:2\nTypes:Creature Human\nPT:2/2\n"},
    // Devoured: the watcher sees any creature its controller sacrificed to Devour. An artifact, so Devour (which
    // sacrifices creatures) can never pick the watcher itself.
    {"devour_watcher", "Name:Test Devour Watcher\nManaCost:2\nTypes:Artifact\n"
                       "T:Mode$ Devoured | ValidDevoured$ Creature.YouCtrl | TriggerZones$ Battlefield | "
                       "Execute$ TrigLife\n"
                       "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"devourer", "Name:Test Devourer\nManaCost:2 R\nTypes:Creature Dragon\nPT:2/2\nK:Devour:1\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Saddler Watcher", "Test Mount Watcher", "Test Crew Rover", "Test Station Watcher",
                             "Test Station Human", "Test Devour Watcher", "Test Devourer", "Test Crewed Watcher"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TrigModesKeywordActionsTest : public ::testing::Test
{
protected:
    LowestRng testRng;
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

    /// Moves the first card called @p name from the library to @p to (a zone name) outside any command.
    static Server_Card *place(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::DECK, ZoneNames::HAND}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int index = 0; index < cards.size(); ++index) {
                if (cards[index]->getName() != name || qstrcmp(from, to) == 0) {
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

    static Server_Card *stackTop(Server_Player *player)
    {
        const QList<Server_Card *> cards = zone(player, ZoneNames::STACK)->getCards();
        return cards.isEmpty() ? nullptr : cards.last();
    }

    /// The private prompt request of a command's events (the one only its responder got).
    static Event_PromptRequest requestOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext) &&
                !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
                return event.GetExtension(Event_PromptRequest::ext);
            }
        }
        return {};
    }

    /// Answers an open prompt through the ordinary command path, so its offers are made as usual.
    Response::ResponseCode
    answer(Server_Player *player, const Event_PromptRequest &request, std::initializer_list<unsigned> options)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(request.prompt().prompt_id());
        for (unsigned option : options) {
            cmd->add_option(option);
        }
        return send(player, command);
    }

    /// Answers the pending resolve's question (the devour prompt keeps it on the game, not in an event).
    Response::ResponseCode answerPending(Server_Player *player, std::initializer_list<unsigned> options)
    {
        const PendingResolve *pending = game->getPendingResolve();
        EXPECT_NE(pending, nullptr);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(pending ? pending->promptId : 0);
        for (unsigned option : options) {
            cmd->add_option(option);
        }
        return send(player, command);
    }

    /// Activates ability @p index of @p card, keeping the events (the cost question, if any).
    Response::ResponseCode activate(Server_Player *player, Server_Card *card, int index, GameEventStorage &ges)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
        cmd->set_card_id(card->getId());
        cmd->set_ability_index(index);
        return player->processGameCommand(command, rc, ges);
    }

    /// Resolves @p card, keeping the events (a prompt it asks, if any).
    Response::ResponseCode resolveWithEvents(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return player->processGameCommand(command, rc, ges);
    }

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return send(player, command);
    }

    /// Moves @p name from the library or hand to the battlefield with a client's Command_MoveCard (the path that
    /// asks a Devour question).
    Server_Card *put(Server_Player *player, const QString &name)
    {
        Server_Card *inHand = place(player, name, ZoneNames::HAND);
        if (!inHand) {
            return nullptr;
        }
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(inHand->getId());
        const QList<Server_Card *> before = zone(player, ZoneNames::TABLE)->getCards();
        EXPECT_EQ(send(player, command), Response::RespOk);
        for (Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
            if (!before.contains(card)) {
                return card;
            }
        }
        return nullptr;
    }

    /// The offered triggers only (not an activated ability token).
    static QList<Server_Card *> triggerOffers(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger() && !card->isOfferedAbility()) {
                result.append(card);
            }
        }
        return result;
    }

    static QStringList offerNames(Server_Player *player)
    {
        QStringList names;
        for (const Server_Card *offer : triggerOffers(player)) {
            names << offer->getName();
        }
        return names;
    }
};

// Canyon Vaulter: a creature that saddles a Mount gets its Saddled trigger when the cost is paid, and the Mount
// gets its BecomesSaddled one when the saddle ability resolves.
TEST_F(TrigModesKeywordActionsTest, SaddlingOffersSaddledThenBecomesSaddled)
{
    startGame();
    place(players[0], "Test Saddler Watcher", ZoneNames::TABLE);
    Server_Card *mount = place(players[0], "Test Mount Watcher", ZoneNames::TABLE);
    ASSERT_NE(mount, nullptr);
    GameEventStorage act;
    ASSERT_EQ(activate(players[0], mount, 0, act), Response::RespOk);
    Server_Card *ability = stackTop(players[0]);
    ASSERT_NE(ability, nullptr);
    const Event_PromptRequest prompt = requestOf(act);
    ASSERT_NE(prompt.prompt().prompt_id(), 0u);
    act.sendToGame(game);
    ASSERT_EQ(answer(players[0], prompt, {0}), Response::RespOk); // the watcher saddles
    EXPECT_EQ(offerNames(players[0]), QStringList{"Test Saddler Watcher"});
    ASSERT_EQ(resolveCmd(players[0], ability), Response::RespOk);
    EXPECT_EQ(offerNames(players[0]), QStringList({"Test Saddler Watcher", "Test Mount Watcher"}))
        << "the Mount became saddled for the first time this turn";
}

// The Saddled mode fires only for a saddle: a card with both a Mode$ Saddled and a Mode$ Crewed line must not get
// both from one action (Reckless Velocitaur's +2/+0 would become +4/+0).
TEST_F(TrigModesKeywordActionsTest, SaddlingOffersSaddledNotCrewed)
{
    startGame();
    place(players[0], "Test Crewed Watcher", ZoneNames::TABLE);
    Server_Card *mount = place(players[0], "Test Mount Watcher", ZoneNames::TABLE);
    ASSERT_NE(mount, nullptr);
    GameEventStorage act;
    ASSERT_EQ(activate(players[0], mount, 0, act), Response::RespOk);
    const Event_PromptRequest prompt = requestOf(act);
    ASSERT_NE(prompt.prompt().prompt_id(), 0u);
    act.sendToGame(game);
    ASSERT_EQ(answer(players[0], prompt, {0}), Response::RespOk); // the watcher saddles
    EXPECT_TRUE(triggerOffers(players[0]).isEmpty()) << "a saddle is not a crew";
}

// ... and crewing offers Crewed, not Saddled.
TEST_F(TrigModesKeywordActionsTest, CrewingOffersCrewedNotSaddled)
{
    startGame();
    place(players[0], "Test Crewed Watcher", ZoneNames::TABLE);
    Server_Card *rover = place(players[0], "Test Crew Rover", ZoneNames::TABLE);
    ASSERT_NE(rover, nullptr);
    GameEventStorage act;
    ASSERT_EQ(activate(players[0], rover, 0, act), Response::RespOk);
    const Event_PromptRequest prompt = requestOf(act);
    ASSERT_NE(prompt.prompt().prompt_id(), 0u);
    act.sendToGame(game);
    ASSERT_EQ(answer(players[0], prompt, {0}), Response::RespOk);
    EXPECT_EQ(offerNames(players[0]), QStringList{"Test Crewed Watcher"});
}

// A Saddled watcher sees nothing when the creature crews instead of saddling.
TEST_F(TrigModesKeywordActionsTest, CrewingDoesNotOfferSaddled)
{
    startGame();
    place(players[0], "Test Saddler Watcher", ZoneNames::TABLE);
    Server_Card *rover = place(players[0], "Test Crew Rover", ZoneNames::TABLE);
    ASSERT_NE(rover, nullptr);
    GameEventStorage act;
    ASSERT_EQ(activate(players[0], rover, 0, act), Response::RespOk);
    const Event_PromptRequest prompt = requestOf(act);
    ASSERT_NE(prompt.prompt().prompt_id(), 0u);
    act.sendToGame(game);
    ASSERT_EQ(answer(players[0], prompt, {0}), Response::RespOk);
    EXPECT_TRUE(triggerOffers(players[0]).isEmpty());
}

// Monoist Gravliner: the Spacecraft watches being stationed, and ValidCrew$ judges the creature that did it.
TEST_F(TrigModesKeywordActionsTest, StationingOffersStationedToTheSpacecraft)
{
    startGame();
    Server_Card *spacecraft = place(players[0], "Test Station Watcher", ZoneNames::TABLE);
    place(players[0], "Test Station Human", ZoneNames::TABLE);
    ASSERT_NE(spacecraft, nullptr);
    GameEventStorage act;
    ASSERT_EQ(activate(players[0], spacecraft, 0, act), Response::RespOk);
    act.sendToGame(game);
    Server_Card *ability = stackTop(players[0]);
    ASSERT_NE(ability, nullptr);
    GameEventStorage res;
    ASSERT_EQ(resolveWithEvents(players[0], ability, res), Response::RespOk);
    const Event_PromptRequest prompt = requestOf(res);
    ASSERT_NE(prompt.prompt().prompt_id(), 0u);
    ASSERT_EQ(answer(players[0], prompt, {0}), Response::RespOk); // the human stations
    EXPECT_EQ(offerNames(players[0]), QStringList{"Test Station Watcher"});
}

// Kresh-style watcher: every creature sacrificed to a Devour question is offered, judged as it was before it left.
TEST_F(TrigModesKeywordActionsTest, DevouringOffersDevouredToTheWatcher)
{
    startGame();
    place(players[0], "Test Devour Watcher", ZoneNames::TABLE);
    place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *devourer = put(players[0], "Test Devourer");
    ASSERT_NE(devourer, nullptr);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answerPending(players[0], {0}), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1) << "the bear was devoured";
    EXPECT_NE(devourer->getCounter(devourer->counterIdForType(QStringLiteral("+1/+1"))), 0);
    EXPECT_EQ(offerNames(players[0]), QStringList{"Test Devour Watcher"});
}

// ValidDevoured$ Creature.YouCtrl is about who controlled the devoured card: another player's watcher sees nothing.
TEST_F(TrigModesKeywordActionsTest, DevouredRespectsYouCtrl)
{
    startGame();
    place(players[1], "Test Devour Watcher", ZoneNames::TABLE);
    place(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(put(players[0], "Test Devourer"), nullptr);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answerPending(players[0], {0}), Response::RespOk);
    EXPECT_TRUE(triggerOffers(players[1]).isEmpty());
}

} // namespace
