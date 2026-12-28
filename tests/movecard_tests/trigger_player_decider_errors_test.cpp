/** @file trigger_player_decider_errors_test.cpp
 *  @brief Game-level tests for #2600: Scourge of the Throne's player-attack gate and resolve-time
 *         "if", Thoughtbound Primoc's Changeling gate/effect agreement, and OptionalDecider$ keeping
 *         the real controller for targeting and APNAP order while the decider holds the offer.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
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
    {"walker", "Name:Test Walker\nManaCost:2 U\nTypes:Planeswalker Jace\nLoyalty:3\n"},
    {"siege", "Name:Test Siege\nManaCost:3 R\nTypes:Battle Siege\nDefense:5\n"},
    {"shifter", "Name:Test Shifter\nManaCost:2\nTypes:Creature Shapeshifter\nPT:1/1\nK:Changeling\n"},
    {"wizard", "Name:Test Wizard\nManaCost:U\nTypes:Creature Human Wizard\nPT:1/1\n"},
    {"hexed", "Name:Test Hexed\nManaCost:G\nTypes:Creature Bear\nPT:2/2\nK:Hexproof\n"},
    {"plain", "Name:Test Plain\nManaCost:G\nTypes:Creature Bear\nPT:2/2\n"},
    {"bell", "Name:Test Upkeep Bell\nManaCost:2\nTypes:Artifact\n"
             "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ Player | TriggerZones$ Battlefield | Execute$ TrigLife\n"
             "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

const char *kRealScripts[][2] = {
    {"l/ley_line.txt", "Ley Line"},
    {"s/scourge_of_the_throne.txt", "Scourge of the Throne"},
    {"t/thoughtbound_primoc.txt", "Thoughtbound Primoc"},
};

QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Walker", "Test Siege", "Test Shifter", "Test Wizard", "Test Hexed", "Test Plain",
                             "Test Upkeep Bell", "Scourge of the Throne", "Thoughtbound Primoc", "Ley Line"}) {
        deck.addCard(name, "main");
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TriggerPlayerDeciderErrorsTest : public ::testing::Test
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
    bool haveLeyLine = false;
    bool haveScourge = false;
    bool havePrimoc = false;

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (const auto &[file, name] : kRealScripts) {
            const QString text = realScript(file);
            if (text.isEmpty()) {
                continue;
            }
            server.library.addScript(file, text);
            if (QLatin1String(name) == QLatin1String("Ley Line")) {
                haveLeyLine = true;
            } else if (QLatin1String(name) == QLatin1String("Scourge of the Throne")) {
                haveScourge = true;
            } else if (QLatin1String(name) == QLatin1String("Thoughtbound Primoc")) {
                havePrimoc = true;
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
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static int countNamed(Server_Player *player, const char *zoneName, const QString &name)
    {
        int count = 0;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            count += card->getName() == name ? 1 : 0;
        }
        return count;
    }

    /// Moves the first card called @p name from the library or hand to @p to (a zone name) outside any command.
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

    Response::ResponseCode nextTurn(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_NextTurn::ext);
        return send(player, command);
    }

    Response::ResponseCode phase(Server_Player *player, int newPhase)
    {
        GameCommand command;
        command.MutableExtension(Command_SetActivePhase::ext)->set_phase(newPhase);
        return send(player, command);
    }

    Response::ResponseCode resolve(Server_Player *player, const Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode answerPrompt(Server_Player *player, unsigned promptId, unsigned option)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(promptId);
        cmd->add_option(option);
        return send(player, command);
    }

    Response::ResponseCode undo(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(player, command);
    }

    static QList<Server_Card *> offers(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                result.append(card);
            }
        }
        return result;
    }

    int triggerIndexFor(const QString &cardName, const QString &execute) const
    {
        const auto found = server.library.find(cardName);
        if (!found) {
            return -1;
        }
        const rules::CardFace &face = found.script->faces[found.face];
        for (int i = 0; i < face.triggers.size(); ++i) {
            if (face.triggers[i].param(QStringLiteral("Execute")).trimmed() == execute) {
                return i;
            }
        }
        return -1;
    }

    Server_Card *offerForExecute(Server_Player *player, const QString &cardName, const QString &execute) const
    {
        const int index = triggerIndexFor(cardName, execute);
        if (index < 0) {
            return nullptr;
        }
        for (Server_Card *offer : offers(player)) {
            if (offer->getOfferedTriggerSource() && offer->getOfferedTriggerSource()->getName() == cardName &&
                offer->getOfferedTrigger() == index) {
                return offer;
            }
        }
        return nullptr;
    }

    static constexpr int kDeclareAttackers = 5;

    Response::ResponseCode declare(Server_Player *player, const Server_Card *card, int defender, int defenderCard = -1)
    {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_defender_player_id(defender);
        cmd.set_defender_card_id(defenderCard);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdDeclareAttacker(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode confirm(Server_Player *player, bool unconfirm = false)
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(Command_ConfirmCombat::ATTACKERS);
        cmd.set_unconfirm(unconfirm);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdConfirmCombat(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }
};

TEST_F(TriggerPlayerDeciderErrorsTest, ScourgeAttackingPlayerWithMostLifeIsOfferedAndUntaps)
{
    if (!haveScourge) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    game->setActivePhase(kDeclareAttackers);
    Server_Card *scourge = place(players[0], "Scourge of the Throne", ZoneNames::TABLE);
    ASSERT_NE(scourge, nullptr);
    ASSERT_EQ(declare(players[0], scourge, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    Server_Card *offer = offerForExecute(players[0], "Scourge of the Throne", "TrigUntap");
    ASSERT_NE(offer, nullptr) << "the tied player has the most life, so the ability triggers";
    ASSERT_TRUE(scourge->getTapped()) << "declaring an attacker tapped it";
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    EXPECT_FALSE(scourge->getTapped()) << "the resolving effect untaps the attacking creature";
}

TEST_F(TriggerPlayerDeciderErrorsTest, ScourgeRechecksMostLifeWhenTheTriggerResolves)
{
    if (!haveScourge) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    GameEventStorage lifeGes;
    players[1]->changeLife(10, lifeGes); // 50: the most life
    lifeGes.sendToGame(game);
    game->setActivePhase(kDeclareAttackers);
    Server_Card *scourge = place(players[0], "Scourge of the Throne", ZoneNames::TABLE);
    ASSERT_NE(scourge, nullptr);
    ASSERT_EQ(declare(players[0], scourge, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    Server_Card *offer = offerForExecute(players[0], "Scourge of the Throne", "TrigUntap");
    ASSERT_NE(offer, nullptr);
    ASSERT_TRUE(scourge->getTapped());

    // Another player takes the lead before the trigger resolves: the intervening "if" is false now.
    players[2]->changeLife(20, lifeGes); // 60 > 50
    lifeGes.sendToGame(game);
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    EXPECT_TRUE(scourge->getTapped()) << "the lapsed condition does nothing";
    EXPECT_EQ(offerForExecute(players[0], "Scourge of the Throne", "TrigUntap"), nullptr);
}

TEST_F(TriggerPlayerDeciderErrorsTest, ScourgeDoesNotTriggerAttackingAPlaneswalker)
{
    if (!haveScourge) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Card *walker = place(players[1], "Test Walker", ZoneNames::TABLE);
    ASSERT_NE(walker, nullptr);
    game->setActivePhase(kDeclareAttackers);
    Server_Card *scourge = place(players[0], "Scourge of the Throne", ZoneNames::TABLE);
    ASSERT_NE(scourge, nullptr);
    ASSERT_EQ(declare(players[0], scourge, players[1]->getPlayerId(), walker->getId()), Response::RespOk);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty())
        << "attacking a planeswalker is not attacking the player with the most life";
}

TEST_F(TriggerPlayerDeciderErrorsTest, ScourgeDoesNotTriggerAttackingABattle)
{
    if (!haveScourge) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Card *siege = place(players[1], "Test Siege", ZoneNames::TABLE);
    ASSERT_NE(siege, nullptr);
    game->setActivePhase(kDeclareAttackers);
    Server_Card *scourge = place(players[0], "Scourge of the Throne", ZoneNames::TABLE);
    ASSERT_NE(scourge, nullptr);
    ASSERT_EQ(declare(players[0], scourge, players[1]->getPlayerId(), siege->getId()), Response::RespOk);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "attacking a battle is not attacking the player with the most life";
}

TEST_F(TriggerPlayerDeciderErrorsTest, PrimocChangelingsOpenTheGateAndAreCountedByTheEffect)
{
    if (!havePrimoc) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    ASSERT_NE(place(players[0], "Thoughtbound Primoc", ZoneNames::TABLE), nullptr);
    ASSERT_NE(place(players[1], "Test Shifter", ZoneNames::TABLE), nullptr);
    ASSERT_EQ(phase(players[0], 1), Response::RespOk);
    const QList<Server_Card *> tokens = offers(players[0]);
    ASSERT_EQ(tokens.size(), 1) << "the Changeling is a Wizard, so its controller has the most";
    EXPECT_EQ(tokens.first()->getName(), "Thoughtbound Primoc");
    ASSERT_EQ(resolve(players[0], tokens.first()), Response::RespOk);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Thoughtbound Primoc"), 0);
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Thoughtbound Primoc"), 1)
        << "the player with the most Wizards (the Changeling) gains control";
}

TEST_F(TriggerPlayerDeciderErrorsTest, PrimocTieInvolvingAChangelingOffersNothing)
{
    if (!havePrimoc) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    ASSERT_NE(place(players[0], "Thoughtbound Primoc", ZoneNames::TABLE), nullptr);
    ASSERT_NE(place(players[1], "Test Wizard", ZoneNames::TABLE), nullptr);
    ASSERT_NE(place(players[2], "Test Shifter", ZoneNames::TABLE), nullptr);
    ASSERT_EQ(phase(players[0], 1), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "both players control one Wizard, so neither has more than each other";
}

TEST_F(TriggerPlayerDeciderErrorsTest, LeyLineOfferIsHeldByTheDeciderWithTheControllersHexproofRules)
{
    if (!haveLeyLine) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    game->nextTurn();
    ASSERT_EQ(game->getActivePlayer(), players[1]->getPlayerId());
    ASSERT_NE(place(players[0], "Ley Line", ZoneNames::TABLE), nullptr);
    Server_Card *ownHexed = place(players[0], "Test Hexed", ZoneNames::TABLE);
    Server_Card *theirHexed = place(players[1], "Test Hexed", ZoneNames::TABLE);
    ASSERT_TRUE(ownHexed && theirHexed);
    ASSERT_EQ(phase(players[1], 1), Response::RespOk);

    const QList<Server_Card *> held = offers(players[1]);
    ASSERT_EQ(held.size(), 1) << "the turn player (the decider) holds the offer";
    EXPECT_EQ(held.first()->getName(), "Ley Line");
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "the controller does not hold the decider's offer";
    Server_Card *offer = held.first();
    EXPECT_EQ(offer->getOfferedEvent().player, players[1]->getPlayerId());
    EXPECT_EQ(offer->getOfferedEvent().abilityController, players[0]->getPlayerId());

    ASSERT_EQ(resolve(players[1], offer), Response::RespOk);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr) << "the decider chooses the target";
    EXPECT_EQ(pending->responderId, players[1]->getPlayerId()) << "the turn player picks the target";

    int ownOption = -1;
    bool hasTheirHexed = false;
    for (int i = 0; i < pending->spec.options.size(); ++i) {
        const PromptOption &option = pending->spec.options.at(i);
        if (option.cardId == ownHexed->getId() && option.playerId == players[0]->getPlayerId()) {
            ownOption = i;
        }
        if (option.cardId == theirHexed->getId() && option.playerId == players[1]->getPlayerId()) {
            hasTheirHexed = true;
        }
    }
    EXPECT_GE(ownOption, 0) << "Ley Line's controller controls the ability, so their own Hexproof creature is legal";
    EXPECT_FALSE(hasTheirHexed) << "an opponent's Hexproof creature can't be targeted by Ley Line's controller";
    ASSERT_GE(ownOption, 0);
    ASSERT_EQ(answerPrompt(players[1], pending->promptId, unsigned(ownOption)), Response::RespOk);

    const QString counter = QStringLiteral("P1P1");
    EXPECT_EQ(ownHexed->getCounter(ownHexed->counterIdForType(counter)), 1);
    EXPECT_EQ(theirHexed->getCounter(theirHexed->counterIdForType(counter)), 0);

    // Undo puts the resolved offer back on the decider's stack, not the controller's.
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_EQ(ownHexed->getCounter(ownHexed->counterIdForType(counter)), 0);
    EXPECT_EQ(offers(players[1]).size(), 1);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(TriggerPlayerDeciderErrorsTest, LeyLineAbilityKeepsItsRealControllersPlaceInApnapOrder)
{
    if (!haveLeyLine) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    game->nextTurn();
    ASSERT_EQ(game->getActivePlayer(), players[1]->getPlayerId());
    ASSERT_NE(place(players[0], "Ley Line", ZoneNames::TABLE), nullptr);
    ASSERT_NE(place(players[2], "Test Upkeep Bell", ZoneNames::TABLE), nullptr);
    ASSERT_EQ(phase(players[1], 1), Response::RespOk);

    const QList<Server_Card *> deciders = offers(players[1]);
    const QList<Server_Card *> bells = offers(players[2]);
    ASSERT_EQ(deciders.size(), 1);
    ASSERT_EQ(bells.size(), 1);
    Server_Card *leyOffer = deciders.first();
    Server_Card *bellOffer = bells.first();
    EXPECT_EQ(leyOffer->getName(), "Ley Line");
    EXPECT_EQ(bellOffer->getName(), "Test Upkeep Bell");

    // Active player is player 1: APNAP puts player 2's trigger first, then player 0's (controlled by player 0,
    // even though player 1 holds its offer) on top. The last entry resolves first.
    const QList<StackRef> &order = game->getStackOrder();
    ASSERT_EQ(order.size(), 2);
    EXPECT_EQ(order.at(0).playerId, players[2]->getPlayerId());
    EXPECT_EQ(order.at(0).cardId, bellOffer->getId());
    EXPECT_EQ(order.at(1).playerId, players[1]->getPlayerId());
    EXPECT_EQ(order.at(1).cardId, leyOffer->getId())
        << "the decider's stack holds the offer, but its controller's seat rank orders it";
}

} // namespace
