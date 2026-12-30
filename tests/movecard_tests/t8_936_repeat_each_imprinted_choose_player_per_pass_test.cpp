/** @file t8_936_repeat_each_imprinted_choose_player_per_pass_test.cpp
 *  @brief Dack Fayden, Helping Hand: the ChoosePlayer inside the RepeatEach over imprinted cards is asked once per
 *         found creature, excluding earlier picks until they run out.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_effect_statics.h"
#include "game/server_game.h"
#include "game/server_mana.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_inc_counter.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/event_reveal_cards.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/repeat_each.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/unless_spec.h>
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

// Dack Fayden, Helping Hand as in the Forge cardsfolder.
const char *kDack =
    "Name:Test Dack\nManaCost:4 W W\nTypes:Legendary Creature Human Advisor\nPT:4/6\n"
    "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigDigUntil | "
    "TriggerDescription$ When Dack enters, reveal cards until you reveal X creature cards.\n"
    "SVar:TrigDigUntil:DB$ DigUntil | Amount$ X | Valid$ Creature.YouOwn | ValidDescription$ creature | "
    "RevealedDestination$ Library | RevealedLibraryPosition$ -1 | FoundDestination$ Battlefield | ImprintFound$ True | "
    "Shuffle$ True | SubAbility$ DBGoad\n"
    "SVar:DBGoad:DB$ Goad | Defined$ Imprinted | Duration$ Permanent | SubAbility$ DBRepeat\n"
    "SVar:DBRepeat:DB$ RepeatEach | RepeatCards$ Card.IsImprinted | RepeatSubAbility$ DBChoosePlayer | SubAbility$ "
    "DBCleanup\n"
    "SVar:DBChoosePlayer:DB$ ChoosePlayer | Defined$ You | Choices$ Opponent.!IsRemembered | RememberChosen$ True | "
    "SubAbility$ DBGiveControl\n"
    "SVar:DBGiveControl:DB$ GainControl | Defined$ Remembered | NewController$ ChosenPlayer\n"
    "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True | ClearImprinted$ True\n"
    "SVar:X:PlayerCountOpponents$Amount\n";

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck(int bears, bool dack)
{
    DeckList deck;
    if (dack) {
        deck.addCard("Test Dack", "main");
    }
    for (int i = 0; i < bears; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DackPassTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[4];
    QuietUserInterface *uis[4] = {};
    Server_Game *game = nullptr;
    Server_Player *players[4] = {};
    ResponseContainer rc{0};
    int count = 3;

    void SetUp() override
    {
        rng = &testRng;
        server.library.addScript("dack", kDack);
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (int i = 0; i < 4; ++i) {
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

    /// @p total players; the caster's deck has Dack and @p bears creature cards.
    void startGame(int total, int bears)
    {
        count = total;
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = total,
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
        for (int i = 0; i < total; ++i) {
            game->addPlayer(uis[i], rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < total; ++i) {
            players[i] = qobject_cast<Server_Player *>(all.value(i));
            ASSERT_NE(players[i], nullptr);
            Command_DeckSelect cmd;
            cmd.set_deck(i == 0 ? makeDeck(bears, true) : makeDeck(0, false));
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

    /// Dack goes from the caster's deck to the hand, then enters the battlefield by a client command so the trigger
    /// is offered.
    Server_Card *enterDack()
    {
        Server_Player *p = players[0];
        Server_Card *dack = nullptr;
        const QList<Server_Card *> deck = zone(p, ZoneNames::DECK)->getCards();
        for (int i = 0; i < deck.size() && !dack; ++i) {
            if (deck[i]->getName() == "Test Dack") {
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(p->moveCard(ges, zone(p, ZoneNames::DECK), {&move}, zone(p, ZoneNames::HAND), 0, 0),
                          Response::RespOk);
                for (Server_Card *c : zone(p, ZoneNames::HAND)->getCards()) {
                    if (c->getName() == "Test Dack") {
                        dack = c;
                    }
                }
            }
        }
        if (!dack) {
            ADD_FAILURE() << "no Dack";
            return nullptr;
        }
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(p->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(dack->getId());
        cmd->set_target_player_id(p->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        GameEventStorage ges;
        EXPECT_EQ(p->processGameCommand(command, rc, ges), Response::RespOk);
        ges.sendToGame(game);
        return zone(p, ZoneNames::TABLE)->getCard(dack->getId());
    }

    Server_Card *offer() const
    {
        for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }

    Response::ResponseCode resolveOffer()
    {
        Server_Card *o = offer();
        EXPECT_NE(o, nullptr);
        if (!o) {
            return Response::RespNameNotFound;
        }
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(o->getId());
        GameEventStorage ges;
        const Response::ResponseCode code = players[0]->processGameCommand(command, rc, ges);
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                refusal = QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        EXPECT_EQ(code, Response::RespOk) << refusal.toStdString();
        ges.sendToGame(game);
        return code;
    }

    QString refusal;

    Response::ResponseCode answer(const QList<int> &picks)
    {
        const PendingResolve *pending = game->getPendingResolve();
        Command_PromptResponse response;
        response.set_prompt_id(pending->promptId);
        for (int pick : picks) {
            response.add_option(pick);
        }
        auto *responder = qobject_cast<Server_Player *>(game->getPlayers().value(pending->responderId));
        GameEventStorage ges;
        ResponseContainer rc2(0);
        const Response::ResponseCode code = responder->cmdPromptResponse(response, rc2, ges);
        ges.sendToGame(game);
        return code;
    }

    /// Bears on the battlefield of @p p that were not there before: counted by name.
    static int bearsOn(Server_Player *p)
    {
        int n = 0;
        for (Server_Card *c : zone(p, ZoneNames::TABLE)->getCards()) {
            n += c->getName() == "Test Bear" ? 1 : 0;
        }
        return n;
    }

    /// Runs Dack's trigger and answers each ChoosePlayer prompt with the first option; returns how many were asked.
    int runAndAnswerFirst()
    {
        EXPECT_NE(enterDack(), nullptr);
        EXPECT_EQ(resolveOffer(), Response::RespOk);
        int asked = 0;
        for (int guard = 0; guard < 10 && game->getPendingResolve(); ++guard) {
            EXPECT_EQ(game->getPendingResolve()->responderId, players[0]->getPlayerId()) << "the caster chooses";
            ++asked;
            EXPECT_EQ(answer({0}), Response::RespOk);
        }
        EXPECT_EQ(game->getPendingResolve(), nullptr);
        return asked;
    }

    static int tappedBears(Server_Player *p)
    {
        int n = 0;
        for (Server_Card *c : zone(p, ZoneNames::TABLE)->getCards()) {
            n += c->getName() == "Test Bear" && c->getTapped() ? 1 : 0;
        }
        return n;
    }

    int goadedBears() const
    {
        int n = 0;
        for (const QString &line : serverrules::effectDescriptions(game, server.library)) {
            n += line.contains(QLatin1String("Test Bear")) && line.contains(QLatin1String("goaded")) ? 1 : 0;
        }
        return n;
    }
};

} // namespace

/// The ids of the players whose battlefield holds each bear, in a stable order: how many bears each opponent holds.
#define BEARS(i) bearsOn(players[i])

TEST_F(DackPassTest, ThreeOpponentsThreeCreaturesEachGoesToADifferentOpponent)
{
    startGame(4, 6);
    EXPECT_EQ(runAndAnswerFirst(), 3); // one question per found creature
    EXPECT_EQ(BEARS(0), 0);
    EXPECT_EQ(BEARS(1), 1);
    EXPECT_EQ(BEARS(2), 1);
    EXPECT_EQ(BEARS(3), 1);
    EXPECT_EQ(goadedBears(), 3);
}

TEST_F(DackPassTest, TwoOpponentsFindTwoCreaturesOneEach)
{
    // X is the number of opponents, so two opponents find two creatures: each opponent gets one.
    startGame(3, 6);
    EXPECT_EQ(runAndAnswerFirst(), 2);
    EXPECT_EQ(BEARS(1), 1);
    EXPECT_EQ(BEARS(2), 1);
}

TEST_F(DackPassTest, FewerCreaturesThanOpponentsGoToDifferentOpponents)
{
    startGame(4, 2);
    EXPECT_EQ(runAndAnswerFirst(), 2);
    EXPECT_EQ(BEARS(0), 0);
    EXPECT_EQ(BEARS(1) + BEARS(2) + BEARS(3), 2);
    EXPECT_LE(BEARS(1), 1);
    EXPECT_LE(BEARS(2), 1);
    EXPECT_LE(BEARS(3), 1);
}

TEST_F(DackPassTest, EachQuestionExcludesThePlayersAlreadyChosen)
{
    startGame(4, 6);
    ASSERT_NE(enterDack(), nullptr);
    ASSERT_EQ(resolveOffer(), Response::RespOk);
    QList<int> sizes;
    for (int guard = 0; guard < 6 && game->getPendingResolve(); ++guard) {
        sizes.append(int(game->getPendingResolve()->spec.options.size()));
        EXPECT_EQ(answer({0}), Response::RespOk) << "answer " << guard;
    }
    EXPECT_EQ(sizes, (QList<int>{3, 2, 1}));
}

TEST_F(DackPassTest, UndoAfterTheChoosePlayerPromptIsRefusedCleanlyBecauseTheLibraryWasShuffled)
{
    startGame(4, 6);
    ASSERT_NE(enterDack(), nullptr);
    ASSERT_EQ(resolveOffer(), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(answer({0}), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    const int promptBefore = game->getPendingResolve()->promptId;
    Command_UndoResolve undo;
    GameEventStorage ges;
    ResponseContainer rc2(0);
    // A dig that shuffled can't be taken back: the undo is refused and changes nothing, so the open question stays.
    EXPECT_NE(players[0]->cmdUndoResolve(undo, rc2, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->promptId, promptBefore);
    EXPECT_EQ(BEARS(0), 3);
    EXPECT_EQ(goadedBears(), 3);
    // The question is still answerable and the resolve finishes with every creature handed over.
    for (int guard = 0; guard < 6 && game->getPendingResolve(); ++guard) {
        EXPECT_EQ(answer({0}), Response::RespOk);
    }
    EXPECT_EQ(BEARS(0), 0);
    EXPECT_EQ(BEARS(1) + BEARS(2) + BEARS(3), 3);
}

TEST_F(DackPassTest, OpponentConcedingMidResolveNeverFinishesTheResolveWithoutMovingCreatures)
{
    startGame(4, 6);
    ASSERT_NE(enterDack(), nullptr);
    ASSERT_EQ(resolveOffer(), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer({0}), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    // The first option of the open question concedes, then is answered: the choice is no longer on the table.
    const int gone = game->getPendingResolve()->spec.options.value(0).playerId;
    Server_Player *leaver = qobject_cast<Server_Player *>(game->getPlayers().value(gone));
    ASSERT_NE(leaver, nullptr);
    Command_Concede concede;
    GameEventStorage cges;
    ResponseContainer crc(0);
    leaver->cmdConcede(concede, crc, cges);
    const Response::ResponseCode code = answer({0});
    // Either the answer is refused, or the resolve really handed the creatures over: never "answered" with nothing
    // done.
    EXPECT_TRUE(code != Response::RespOk || BEARS(0) == 0) << "the resolve finished without moving the creatures";
}

TEST_F(DackPassTest, OtherPerPassChoosePlayerShapesStayRefused)
{
    const QMap<QString, QString> svars{
        {"DBDig", "DB$ DigUntil | Amount$ 2 | Valid$ Creature.YouOwn | FoundDestination$ Battlefield | "
                  "ImprintFound$ True | SubAbility$ DBRepeat"},
        {"DBRepeat", "DB$ RepeatEach | RepeatCards$ Card.IsImprinted | RepeatSubAbility$ DBChoose"},
        {"DBChoose", "DB$ ChoosePlayer | Defined$ You | Choices$ Player | RememberChosen$ True | SubAbility$ DBGive"},
        {"DBGive", "DB$ GainControl | Defined$ Remembered | NewController$ ChosenPlayer"}};
    const auto plan = rules::RepeatEachPlan::parse(rules::ScriptAbility::parse(svars.value("DBRepeat")), svars);
    EXPECT_TRUE(plan.reasons.contains(QStringLiteral("param:RepeatEach.RepeatCards:imprinted-choose-player")))
        << plan.reasons.join(",").toStdString();
}

TEST_F(DackPassTest, TheRealCardIsNowSupported)
{
    const rules::CardScript script = rules::CardScript::parse(QString::fromUtf8(kDack));
    const QMap<QString, QString> &svars = script.faces[0].svars;
    const auto plan = rules::RepeatEachPlan::parse(rules::ScriptAbility::parse(svars.value("DBRepeat")), svars);
    EXPECT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
}
