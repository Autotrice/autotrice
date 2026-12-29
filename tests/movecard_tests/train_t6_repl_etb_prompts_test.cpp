/** @file train_t6_repl_etb_prompts_test.cpp
 *  @brief T6: `R:Event$ Moved | Destination$ Battlefield | ReplaceWith$ PayBeforeETB` enter questions: the
 *         sacrifice-or-graveyard family (Lotus Vale, Kjeldoran Outpost, Scorched Ruins) keeps the entering card only
 *         when the controller sacrificed what the line asks for, else the card goes to its owner's graveyard.
 *         Scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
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
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <memory>

// This test is standalone (not in grouped-tests.cmake), so it provides the rng the server library references.
RNG_Abstract *rng = nullptr;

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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    // Watches anything entering, to prove a PayBefore card that never made it does not fire enter triggers.
    {"watcher", "Name:Test Watcher\nManaCost:2\nTypes:Enchantment\n"
                "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature,Land | "
                "TriggerZones$ Battlefield | Execute$ TrigGain | TriggerDescription$ any\n"
                "SVar:TrigGain:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    // Watches anything dying, to prove a PayBefore card that never entered raises no dies/leaves trigger.
    {"reaper", "Name:Test Reaper\nManaCost:2\nTypes:Enchantment\n"
               "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Creature,Land | "
               "TriggerZones$ Battlefield | Execute$ TrigGain | TriggerDescription$ dies\n"
               "SVar:TrigGain:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    // Lotus Vale / Scorched Ruins: sacrifice two untapped lands or the entering land goes to the graveyard.
    {"vale", "Name:Test Vale\nManaCost:no cost\nTypes:Land\n"
             "R:Event$ Moved | Destination$ Battlefield | ValidCard$ Card.Self | ReplaceWith$ PayBeforeETB\n"
             "SVar:PayBeforeETB:DB$ Sacrifice | SacValid$ Land.untapped | Defined$ You | RememberSacrificed$ True | "
             "Amount$ 2 | StrictAmount$ True | SubAbility$ MoveToGraveyard\n"
             "SVar:MoveToGraveyard:DB$ ChangeZone | Origin$ All | Destination$ Graveyard | Defined$ ReplacedCard | "
             "ConditionCheckSVar$ X | ConditionSVarCompare$ LT2 | SubAbility$ MoveToBattlefield\n"
             "SVar:MoveToBattlefield:DB$ ChangeZone | Origin$ All | Destination$ Battlefield | "
             "Defined$ ReplacedCard | ConditionCheckSVar$ X | ConditionSVarCompare$ GE2 | SubAbility$ DBCleanup\n"
             "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
             "SVar:X:Remembered$Amount\n"},
    // Kjeldoran Outpost: one Forest, no Amount$ (so one), graveyard on EQ0.
    {"outpost", "Name:Test Outpost\nManaCost:no cost\nTypes:Land\n"
                "R:Event$ Moved | Destination$ Battlefield | ValidCard$ Card.Self | ReplaceWith$ PayBeforeETB\n"
                "SVar:PayBeforeETB:DB$ Sacrifice | SacValid$ Forest | Defined$ You | RememberSacrificed$ True | "
                "SubAbility$ MoveToGraveyard\n"
                "SVar:MoveToGraveyard:DB$ ChangeZone | Origin$ All | Destination$ Graveyard | Defined$ ReplacedCard | "
                "ConditionCheckSVar$ X | ConditionSVarCompare$ EQ0 | SubAbility$ MoveToBattlefield\n"
                "SVar:MoveToBattlefield:DB$ ChangeZone | Origin$ All | Destination$ Battlefield | "
                "Defined$ ReplacedCard | ConditionCheckSVar$ X | ConditionSVarCompare$ EQ1 | SubAbility$ DBCleanup\n"
                "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
                "SVar:X:Remembered$Amount\n"},
    // The condition must count what was remembered; anything else stays manual.
    {"odd", "Name:Test Odd\nManaCost:no cost\nTypes:Land\n"
            "R:Event$ Moved | Destination$ Battlefield | ValidCard$ Card.Self | ReplaceWith$ PayBeforeETB\n"
            "SVar:PayBeforeETB:DB$ Sacrifice | SacValid$ Land | Defined$ You | RememberSacrificed$ True | "
            "SubAbility$ MoveToGraveyard\n"
            "SVar:MoveToGraveyard:DB$ ChangeZone | Origin$ All | Destination$ Graveyard | Defined$ ReplacedCard | "
            "ConditionCheckSVar$ X | ConditionSVarCompare$ EQ0 | SubAbility$ MoveToBattlefield\n"
            "SVar:MoveToBattlefield:DB$ ChangeZone | Origin$ All | Destination$ Battlefield | "
            "Defined$ ReplacedCard | ConditionCheckSVar$ X | ConditionSVarCompare$ EQ1\n"
            "SVar:X:Count$Valid Land.YouCtrl\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Vale", "Test Vale", "Test Outpost", "Test Bear", "Test Watcher", "Test Reaper"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ReplEtbPromptsTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    ResponseContainer rc{0};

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
        startGame();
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
                          .automateCardEffects = automate};
        game = new Server_Game(config, &room);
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
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        return player->processGameCommand(command, rc, ges);
    }

    /// Moves a card between zones with a client's Command_MoveCard, so the server recomputes afterwards.
    Server_Card *move(Server_Player *player, Server_Card *card, const char *toZone)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(card->getZone()->getName().toStdString());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(toZone);
        cmd->set_x(0);
        cmd->set_y(0);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        const QList<Server_Card *> before = zone(player, toZone)->getCards();
        EXPECT_EQ(send(player, command), Response::RespOk);
        for (Server_Card *moved : zone(player, toZone)->getCards()) {
            if (!before.contains(moved)) {
                return moved;
            }
        }
        return nullptr;
    }

    /// Takes the first card called @p name from hand or library to the battlefield.
    Server_Card *put(Server_Player *player, const QString &name)
    {
        Server_Card *inHand = nullptr;
        for (Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
            if (card->getName() == name) {
                inHand = card;
                break;
            }
        }
        if (!inHand) {
            const QList<Server_Card *> deck = zone(player, ZoneNames::DECK)->getCards();
            for (int i = 0; i < deck.size() && !inHand; ++i) {
                if (deck[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, ZoneNames::HAND)->getCards();
                    CardToMove cardMove;
                    cardMove.set_card_id(i);
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::DECK), {&cardMove},
                                               zone(player, ZoneNames::HAND), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, ZoneNames::HAND)->getCards()) {
                        if (!before.contains(moved)) {
                            inHand = moved;
                        }
                    }
                }
            }
        }
        if (!inHand) {
            ADD_FAILURE() << "no " << name.toStdString();
            return nullptr;
        }
        return move(player, inHand, ZoneNames::TABLE);
    }

    int countNamed(Server_Player *player, const char *zoneName, const QString &name)
    {
        int count = 0;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            count += card->getName() == name ? 1 : 0;
        }
        return count;
    }

    /// The triggers offered to @p player, as the cards waiting on their stack.
    QList<Server_Card *> offers(Server_Player *player)
    {
        QList<Server_Card *> found;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                found.append(card);
            }
        }
        return found;
    }

    /// Answers the open prompt with @p options (empty: decline).
    Response::ResponseCode answer(Server_Player *player, std::initializer_list<unsigned> options)
    {
        const PendingResolve *pending = game->getPendingResolve();
        EXPECT_NE(pending, nullptr);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(pending ? pending->promptId : 0);
        for (unsigned o : options) {
            cmd->add_option(o);
        }
        return send(player, command);
    }
};

const rules::CardFace faceOf(const QString &text)
{
    return rules::CardScript::parse(text).faces[0];
}

QString scriptText(const char *path)
{
    for (const auto &[name, text] : kScripts) {
        if (QLatin1String(name) == QLatin1String(path)) {
            return QString::fromLatin1(text);
        }
    }
    return {};
}

} // namespace

TEST(ReplEtbPromptsSpec, SacrificeOrGraveyardLineIsAnEnterPrompt)
{
    const rules::CardFace face = faceOf(scriptText("vale"));
    const rules::ReplacementSpec spec = rules::ReplacementSpec::parse(face, face.replacements.first());
    ASSERT_EQ(spec.kind, rules::ReplacementSpec::EnterPromptLine);
    EXPECT_EQ(spec.enterPrompt.kind, rules::ReplacementSpec::EnterPrompt::Kind::PayBefore);
    EXPECT_TRUE(spec.enterPrompt.reasons.isEmpty()) << spec.enterPrompt.reasons.join(", ").toStdString();
    EXPECT_EQ(spec.enterPrompt.paySelector, QString("Land.untapped"));
    EXPECT_EQ(spec.enterPrompt.payAmount, 2);
    EXPECT_FALSE(rules::checkSupport(face).etbVetoed);
}

TEST(ReplEtbPromptsSpec, OnePermanentWithoutAnAmountIsTheDefaultOne)
{
    const rules::CardFace face = faceOf(scriptText("outpost"));
    const rules::ReplacementSpec spec = rules::ReplacementSpec::parse(face, face.replacements.first());
    ASSERT_EQ(spec.kind, rules::ReplacementSpec::EnterPromptLine);
    EXPECT_EQ(spec.enterPrompt.kind, rules::ReplacementSpec::EnterPrompt::Kind::PayBefore);
    EXPECT_EQ(spec.enterPrompt.paySelector, QString("Forest"));
    EXPECT_EQ(spec.enterPrompt.payAmount, 1);
}

TEST(ReplEtbPromptsSpec, AConditionThatDoesNotCountTheSacrificedCardsStaysVetoed)
{
    const rules::CardFace face = faceOf(scriptText("odd"));
    const rules::ReplacementSpec spec = rules::ReplacementSpec::parse(face, face.replacements.first());
    EXPECT_EQ(spec.kind, rules::ReplacementSpec::Unsupported);
    EXPECT_FALSE(spec.enterPrompt.reasons.isEmpty());
    EXPECT_TRUE(rules::checkSupport(face).etbVetoed);
}

TEST_F(ReplEtbPromptsTest, PayingTheSacrificeKeepsTheCard)
{
    put(players[0], "Forest");
    put(players[0], "Forest");
    put(players[0], "Test Watcher");
    Server_Card *vale = put(players[0], "Test Vale");
    ASSERT_NE(vale, nullptr);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    EXPECT_TRUE(pending->enterPayBefore);
    EXPECT_EQ(pending->spec.kind, PromptSpec::PickCards);
    ASSERT_EQ(pending->spec.options.size(), 2);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "the Vale's enter trigger waits for the answer";
    EXPECT_EQ(answer(players[0], {0, 1}), Response::RespOk);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Vale"), 1);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Forest"), 0);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Vale"), 0);
    EXPECT_EQ(offers(players[0]).size(), 1) << "it did enter, so its enter trigger fires once";
}

TEST_F(ReplEtbPromptsTest, NotPayingSendsTheCardToItsOwnersGraveyard)
{
    put(players[0], "Forest");
    put(players[0], "Forest");
    ASSERT_NE(put(players[0], "Test Vale"), nullptr);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(answer(players[0], {}), Response::RespOk);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Vale"), 0);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Vale"), 1);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Forest"), 2);
}

TEST_F(ReplEtbPromptsTest, APartialSacrificeConsumesNothing)
{
    // The line keeps the card only when every asked permanent is paid: half an answer loses no land for nothing.
    put(players[0], "Forest");
    put(players[0], "Forest");
    ASSERT_NE(put(players[0], "Test Vale"), nullptr);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    ASSERT_EQ(pending->spec.options.size(), 2);
    EXPECT_EQ(answer(players[0], {0}), Response::RespOk);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Forest"), 2);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Vale"), 1);
}

TEST_F(ReplEtbPromptsTest, NotPayingFiresNoEnterOrDiesTrigger)
{
    // The card never entered: neither "whenever a land enters" nor "whenever a land dies" may see it.
    put(players[0], "Test Watcher");
    put(players[0], "Test Reaper");
    ASSERT_NE(put(players[0], "Test Vale"), nullptr);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(answer(players[0], {}), Response::RespOk);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Vale"), 1);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(ReplEtbPromptsTest, WithNothingToSacrificeTheCardStillGoesToTheGraveyard)
{
    ASSERT_NE(put(players[0], "Test Vale"), nullptr);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    EXPECT_EQ(pending->spec.max, 0);
    EXPECT_EQ(answer(players[0], {}), Response::RespOk);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Vale"), 0);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Vale"), 1);
}

TEST_F(ReplEtbPromptsTest, OneForestKeepsTheOutpost)
{
    put(players[0], "Forest");
    ASSERT_NE(put(players[0], "Test Outpost"), nullptr);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(answer(players[0], {0}), Response::RespOk);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Outpost"), 1);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Forest"), 0);
}
