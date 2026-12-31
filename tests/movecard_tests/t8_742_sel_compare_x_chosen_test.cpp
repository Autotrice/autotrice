/** @file t8_742_sel_compare_x_chosen_test.cpp
 *  @brief t8-742: stat filters compared with the number a permanent chose as it entered. Scripts are made-up copies
 *         in Forge syntax; the real scripts are read from FORGE_CARDSFOLDER.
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

#include <QFile>
#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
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

/// A permanent whose trigger fires when an opponent draws: "AB$ GainLife | Cost$ <cost>" with a SubAbility, so a run
/// of the whole chain gains 3 + 2 = 5 life.
#define COST_WATCHER(path, name, cost, extra)                                                                          \
    {                                                                                                                  \
        path, "Name:" name "\nManaCost:3 W\nTypes:Artifact\n"                                                          \
              "T:Mode$ Drawn | ValidCard$ Card.OppOwn | TriggerZones$ Battlefield | Execute$ TrigA" extra "\n"         \
              "SVar:TrigA:AB$ GainLife | Cost$ " cost " | LifeAmount$ 3 | SubAbility$ DBMore\n"                        \
              "SVar:DBMore:DB$ GainLife | LifeAmount$ 2\n"                                                             \
    }

/// G9c: like COST_WATCHER, but the cost's amount is the SVar X (@p expr) and the first link gains X life.
#define COST_WATCHER_X(path, name, cost, expr)                                                                         \
    {                                                                                                                  \
        path, "Name:" name "\nManaCost:3 W\nTypes:Artifact\n"                                                          \
              "T:Mode$ Drawn | ValidCard$ Card.OppOwn | TriggerZones$ Battlefield | Execute$ TrigA\n"                  \
              "SVar:TrigA:AB$ GainLife | Cost$ " cost " | LifeAmount$ X | SubAbility$ DBMore\n"                        \
              "SVar:DBMore:DB$ GainLife | LifeAmount$ 2\n"                                                             \
              "SVar:X:" expr "\n"                                                                                      \
    }

const char *kScripts[][2] = {
    {"comm", "Name:Test Comm\nManaCost:W U\nTypes:Legendary Creature Human\nPT:2/3\n"
             "K:ETBReplacement:Other:ChooseNumber\n"
             "SVar:ChooseNumber:DB$ ChooseNumber | Min$ 0 | Max$ 10 | Defined$ You\n"
             "T:Mode$ SpellCast | ValidCard$ Card.cmcEQChosen | ValidActivatingPlayer$ Opponent | "
             "TriggerZones$ Battlefield | Execute$ TrigDraw\n"
             "SVar:TrigDraw:DB$ Draw\n"},
    {"lockbox", "Name:Test Lockbox\nManaCost:1 R\nTypes:Artifact\n"
                "K:ETBReplacement:Other:ChooseNum\n"
                "SVar:ChooseNum:DB$ ChooseNumber | Secretly$ True | Min$ 1 | Max$ 20 | KeepSecret$ True\n"
                "T:Mode$ SpellCast | ValidCard$ Card.cmcEQCount$ChosenNumber | TriggerZones$ Battlefield | "
                "ValidActivatingPlayer$ Opponent | Execute$ TrigCopy\n"
                "SVar:TrigCopy:AB$ CopySpellAbility | Cost$ Mandatory Sac<1/CARDNAME> | "
                "Defined$ TriggeredSpellAbility | AILogic$ Always | MayChooseTarget$ True\n"},
    {"talion", "Name:Test Talion\nManaCost:2 U B\nTypes:Legendary Creature Faerie Noble\nPT:3/4\n"
               "K:ETBReplacement:Other:ChooseNumber\n"
               "SVar:ChooseNumber:DB$ ChooseNumber | Min$ 1 | Max$ 10 | Defined$ You\n"
               "T:Mode$ SpellCast | ValidCard$ Card.cmcEQChosen,Card.powerEQChosen,Card.toughnessEQChosen | "
               "ValidActivatingPlayer$ Opponent | TriggerZones$ Battlefield | Execute$ TrigDrain\n"
               "SVar:TrigDrain:DB$ LoseLife | Defined$ TriggeredActivator | LifeAmount$ 2 | SubAbility$ DBDraw\n"
               "SVar:DBDraw:DB$ Draw\n"},
    {"marvels", "Name:Test Marvels\nManaCost:2 U\nTypes:Legendary Creature Human\nPT:2/2\n"
                "K:ETBReplacement:Other:ChooseNum\n"
                "SVar:ChooseNum:DB$ ChooseNumber | Min$ 1\n"
                "T:Mode$ SpellCast | ValidCard$ Card.powerEQX,Card.toughnessEQX,Card.baseLoyaltyEQX | "
                "ValidActivatingPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigAnim\n"
                "SVar:TrigAnim:DB$ Animate | ValidTgts$ Artifact,Creature | Types$ Artifact,Creature | Power$ X | "
                "Toughness$ X\n"
                "SVar:X:Count$ChosenNumber\n"},
    // Power 5, toughness 4, mana value 3.
    {"brute", "Name:Test Brute\nManaCost:2 G\nTypes:Creature Beast\nPT:5/4\n"},
    // Power 4, toughness 2, mana value 3.
    {"ogre", "Name:Test Ogre\nManaCost:2 R\nTypes:Creature Ogre\nPT:4/2\n"},
    // Mana value 2, 1/1.
    {"imp", "Name:Test Imp\nManaCost:1 B\nTypes:Creature Imp\nPT:1/1\n"},
    {"walker", "Name:Test Walker\nManaCost:2 U\nTypes:Legendary Planeswalker Test\nLoyalty:4\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Comm", "Test Lockbox", "Test Talion", "Test Marvels", "Test Brute", "Test Ogre",
                             "Test Imp", "Test Walker"}) {
        deck.addCard(name, "main");
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

QStringList reasonsOf(const rules::CardFace &face)
{
    const rules::FaceSupport s = rules::checkSupport(face);
    QStringList out = s.vetoReasons;
    for (const rules::AbilitySupport &a : s.abilities) {
        out += a.reasons;
    }
    return out;
}

class ChosenNumberTest : public ::testing::Test
{
protected:
    QuietRng testRng;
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
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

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
                            return moved;
                        }
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        resolveFromUnder(player, cmd.card_id(), ges);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    /// A card from the library or hand to @p to, outside any command (so nothing triggers off it).
    Server_Card *place(Server_Player *p, const QString &name, const char *to)
    {
        return put(p, name, to);
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        resolveFromUnder(player, command, ges);
        const Response::ResponseCode code = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return code;
    }

    Response::ResponseCode moveCmd(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        return send(player, command);
    }

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode answer(const QList<int> &picks)
    {
        const PendingResolve *pending = game->getPendingResolve();
        Command_PromptResponse response;
        response.set_prompt_id(pending->promptId);
        for (int pick : picks) {
            response.add_option(pick);
        }
        auto *responder = qobject_cast<Server_Player *>(game->getPlayers().value(pending->responderId));
        GameCommand command;
        command.MutableExtension(Command_PromptResponse::ext)->CopyFrom(response);
        return send(responder, command);
    }

    /// Answers a number prompt (PickAmounts) with @p amount for its one option.
    Response::ResponseCode answerAmount(int amount)
    {
        const PendingResolve *pending = game->getPendingResolve();
        Command_PromptResponse response;
        response.set_prompt_id(pending->promptId);
        response.add_amount(amount);
        auto *responder = qobject_cast<Server_Player *>(game->getPlayers().value(pending->responderId));
        GameCommand command;
        command.MutableExtension(Command_PromptResponse::ext)->CopyFrom(response);
        return send(responder, command);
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

    Response::ResponseCode cancelPrompt()
    {
        Command_PromptResponse response;
        response.set_prompt_id(game->getPendingResolve()->promptId);
        response.set_cancel(true);
        GameEventStorage ges;
        ResponseContainer rc(0);
        return players[0]->cmdPromptResponse(response, rc, ges);
    }

    Response::ResponseCode undo()
    {
        GameEventStorage ges;
        return undoResolve(players[0], ges);
    }

    /// Player 0 moves @p name from hand to the battlefield by hand, so the enters hook asks for the number.
    Server_Card *enter(const QString &name)
    {
        Server_Card *card = place(players[0], name, ZoneNames::HAND);
        EXPECT_EQ(moveCmd(players[0], card, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
        return zone(players[0], ZoneNames::TABLE)->getCard(card->getId());
    }

    /// @p player casts @p name (hand to stack); returns how many triggers player 0 is newly offered.
    int cast(Server_Player *player, const QString &name)
    {
        const int before = offers(players[0]).size();
        Server_Card *card = place(player, name, ZoneNames::HAND);
        EXPECT_EQ(moveCmd(player, card, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
        return offers(players[0]).size() - before;
    }
};
} // namespace

TEST(ChosenNumberFilters, ScriptCopiesAreFullySupported)
{
    for (const auto &[path, text] : kScripts) {
        const rules::CardScript script = rules::CardScript::parse(QString::fromLatin1(text));
        EXPECT_EQ(reasonsOf(script.faces[0]).join(",").toStdString(), "") << path;
    }
}

TEST(ChosenNumberFilters, RealForgeScriptsAreFullySupported)
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    if (folder.isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    for (const char *path : {"n/nyota_uhura_communications.txt", "o/ominous_lockbox.txt",
                             "f/fluros_of_myras_marvels.txt", "t/talion_the_kindly_lord.txt"}) {
        QFile file(folder + QLatin1Char('/') + QLatin1String(path));
        ASSERT_TRUE(file.open(QIODevice::ReadOnly)) << path;
        const rules::CardScript script = rules::CardScript::parse(QString::fromUtf8(file.readAll()));
        EXPECT_EQ(reasonsOf(script.faces[0]).join(",").toStdString(), "") << path;
    }
}

// A resolve-time ChooseNumber would pick a number the permanent does not keep, so the filter stays manual then.
TEST(ChosenNumberFilters, NumberNotChosenOnEntryStaysManual)
{
    const rules::CardScript script = rules::CardScript::parse(QStringLiteral(
        "Name:Test\nManaCost:1\nTypes:Artifact\n"
        "A:AB$ ChooseNumber | Cost$ T | Min$ 1 | Max$ 3\n"
        "T:Mode$ SpellCast | ValidCard$ Card.cmcEQChosen | TriggerZones$ Battlefield | Execute$ TrigDraw\n"
        "SVar:TrigDraw:DB$ Draw\n"));
    EXPECT_TRUE(reasonsOf(script.faces[0]).contains(QStringLiteral("trigger-valid:Card.cmcEQChosen")));
}

TEST_F(ChosenNumberTest, EnteringAsksForTheNumberAndManaValueIsComparedWithIt)
{
    startGame();
    Server_Card *comm = enter(QStringLiteral("Test Comm"));
    ASSERT_NE(comm, nullptr);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::PickMode);
    EXPECT_EQ(game->getPendingResolve()->spec.options.size(), 11);
    ASSERT_EQ(answer({3}), Response::RespOk);
    EXPECT_EQ(comm->getChosenNumber(), std::optional<int>(3));
    EXPECT_TRUE(comm->chosenSummary().contains(QLatin1Char('3')));
    EXPECT_EQ(cast(players[1], QStringLiteral("Test Imp")), 0);
    EXPECT_EQ(cast(players[1], QStringLiteral("Test Brute")), 1);
}

TEST_F(ChosenNumberTest, UndoForgetsTheNumber)
{
    startGame();
    Server_Card *comm = enter(QStringLiteral("Test Comm"));
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer({3}), Response::RespOk);
    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_FALSE(comm->getChosenNumber().has_value());
    EXPECT_TRUE(comm->chosenSummary().isEmpty());
    EXPECT_TRUE(comm->getAnnotation().isEmpty());
    EXPECT_EQ(cast(players[1], QStringLiteral("Test Brute")), 0);
}

TEST_F(ChosenNumberTest, DeclinedNumberOffersNothing)
{
    startGame();
    Server_Card *comm = enter(QStringLiteral("Test Comm"));
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(cancelPrompt(), Response::RespOk);
    EXPECT_FALSE(comm->getChosenNumber().has_value());
    EXPECT_EQ(cast(players[1], QStringLiteral("Test Brute")), 0);
}

TEST_F(ChosenNumberTest, LeavingTheBattlefieldForgetsTheNumber)
{
    startGame();
    Server_Card *comm = enter(QStringLiteral("Test Comm"));
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer({3}), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], comm, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    for (const Server_Card *c : zone(players[0], ZoneNames::GRAVE)->getCards()) {
        EXPECT_FALSE(c->getChosenNumber().has_value());
    }
}

TEST_F(ChosenNumberTest, ResolvingThePermanentSpellAsksForTheNumber)
{
    startGame();
    Server_Card *spell = place(players[0], QStringLiteral("Test Comm"), ZoneNames::STACK);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer({2}), Response::RespOk);
    ASSERT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1);
    Server_Card *comm = zone(players[0], ZoneNames::TABLE)->getCards().first();
    EXPECT_EQ(comm->getChosenNumber(), std::optional<int>(2));
    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 0);
    for (const Server_Card *c : zone(players[0], ZoneNames::STACK)->getCards()) {
        EXPECT_FALSE(c->getChosenNumber().has_value());
    }
}

TEST_F(ChosenNumberTest, SecretNumberIsNotPublishedButStillTriggers)
{
    startGame();
    Server_Card *box = enter(QStringLiteral("Test Lockbox"));
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.options.size(), 20);
    ASSERT_EQ(answer({2}), Response::RespOk); // the number 3
    EXPECT_EQ(box->getChosenNumber(), std::optional<int>(3));
    EXPECT_TRUE(box->chosenSummary().isEmpty());
    EXPECT_FALSE(box->getAnnotation().contains(QLatin1Char('3')));
    EXPECT_EQ(cast(players[1], QStringLiteral("Test Imp")), 0);
    EXPECT_EQ(cast(players[1], QStringLiteral("Test Brute")), 1);
    // The copy trigger sacrifices the Lockbox as its cost, then copies the spell.
    Server_Card *offer = offers(players[0]).first();
    ASSERT_EQ(resolveCmd(players[0], offer), Response::RespOk);
    while (game->getPendingResolve() != nullptr) {
        ASSERT_EQ(answer({0}), Response::RespOk);
    }
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCard(box->getId()), nullptr) << "sacrificed";
    int spells = 0;
    for (const Server_Card *c : zone(players[0], ZoneNames::STACK)->getCards()) {
        spells += c->getName() == QLatin1String("Test Brute") ? 1 : 0;
    }
    EXPECT_EQ(spells, 1) << "the copy, controlled by the Lockbox's controller";
}

TEST_F(ChosenNumberTest, PowerAndToughnessAreComparedWithTheNumber)
{
    startGame();
    enter(QStringLiteral("Test Talion"));
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer({3}), Response::RespOk); // the number 4
    EXPECT_EQ(cast(players[1], QStringLiteral("Test Imp")), 0);
    EXPECT_EQ(cast(players[1], QStringLiteral("Test Brute")), 1);  // toughness 4
    EXPECT_EQ(cast(players[1], QStringLiteral("Test Walker")), 0); // no power, mana value 3
    const int life = players[1]->getLifeTotal();
    const int hand = zone(players[0], ZoneNames::HAND)->getCards().size();
    Server_Card *offer = offers(players[0]).first();
    ASSERT_EQ(resolveCmd(players[0], offer), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), life - 2);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand + 1);
}

TEST_F(ChosenNumberTest, UnboundedNumberComparesPrintedLoyaltyAndFeedsX)
{
    startGame();
    Server_Card *marvels = enter(QStringLiteral("Test Marvels"));
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::PickAmounts);
    EXPECT_EQ(answerAmount(0), Response::RespContextError) << "below Min$ 1";
    ASSERT_EQ(answerAmount(4), Response::RespOk);
    EXPECT_EQ(marvels->getChosenNumber(), std::optional<int>(4));
    EXPECT_EQ(cast(players[0], QStringLiteral("Test Imp")), 0);
    EXPECT_EQ(cast(players[0], QStringLiteral("Test Walker")), 1); // loyalty 4
    Server_Card *offer = offers(players[0]).first();
    ASSERT_EQ(resolveCmd(players[0], offer), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the target is asked";
    ASSERT_EQ(answer({0}), Response::RespOk);
    EXPECT_EQ(marvels->getPT(), QStringLiteral("4/4"));
}

TEST_F(ChosenNumberTest, PowerAndToughnessEqualToXAreComparedWithTheNumber)
{
    startGame();
    enter(QStringLiteral("Test Marvels"));
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answerAmount(4), Response::RespOk);
    EXPECT_EQ(cast(players[0], QStringLiteral("Test Imp")), 0);
    EXPECT_EQ(cast(players[0], QStringLiteral("Test Ogre")), 1);  // power 4
    EXPECT_EQ(cast(players[0], QStringLiteral("Test Brute")), 1); // toughness 4
}

/// CR 608.2h: Marvels leaves before its trigger resolves; the trigger uses the number it had, not nothing.
TEST_F(ChosenNumberTest, TriggerUsesTheLastKnownNumberAfterTheSourceLeaves)
{
    startGame();
    Server_Card *marvels = enter(QStringLiteral("Test Marvels"));
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answerAmount(4), Response::RespOk);
    Server_Card *brute = place(players[0], QStringLiteral("Test Brute"), ZoneNames::TABLE);
    ASSERT_EQ(cast(players[0], QStringLiteral("Test Walker")), 1);
    ASSERT_EQ(moveCmd(players[0], marvels, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1) << "the trigger stays on the stack";
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    while (game->getPendingResolve() != nullptr) {
        ASSERT_EQ(answer({0}), Response::RespOk);
    }
    EXPECT_EQ(brute->getPT(), QStringLiteral("4/4"));
}

/// CR 400.7: Marvels is flickered and names a new number before its old trigger resolves; the trigger keeps the
/// number the old object had.
TEST_F(ChosenNumberTest, TriggerDoesNotReadTheNumberOfAFlickeredSource)
{
    startGame();
    Server_Card *marvels = enter(QStringLiteral("Test Marvels"));
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answerAmount(4), Response::RespOk);
    Server_Card *brute = place(players[0], QStringLiteral("Test Brute"), ZoneNames::TABLE);
    ASSERT_EQ(cast(players[0], QStringLiteral("Test Walker")), 1);
    ASSERT_EQ(moveCmd(players[0], marvels, ZoneNames::TABLE, ZoneNames::HAND), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], marvels, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answerAmount(7), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    while (game->getPendingResolve() != nullptr) {
        ASSERT_EQ(answer({0}), Response::RespOk);
    }
    int fours = 0;
    for (Server_Card *c : zone(players[0], ZoneNames::TABLE)->getCards()) {
        EXPECT_NE(c->getPT(), QStringLiteral("7/7")) << c->getName().toStdString();
        fours += c->getPT() == QStringLiteral("4/4") ? 1 : 0;
    }
    EXPECT_EQ(fours, 1);
    (void)brute;
}
