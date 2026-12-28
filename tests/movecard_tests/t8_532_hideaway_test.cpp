/** @file t8_532_hideaway_test.cpp
 *  @brief T8-532 Hideaway: the keyword expands into an enters trigger that digs N cards, exiles one face down and puts
 *         the rest on the bottom; the Dig's exiles are recorded as exiled with the source, so the card's own
 *         `Defined$ ExiledWith` lines find them, and undo drops the record. Made-up scripts only.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_effect_statics.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <algorithm>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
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
    {"hideaway", "Name:Test Hideaway\nManaCost:2\nTypes:Artifact\nK:Hideaway:4\n"
                 "A:AB$ ChangeZone | Cost$ T | Defined$ ExiledWith | Origin$ Exile | Destination$ Hand\n"},
    {"hideaway_two", "Name:Test Hideaway Two\nManaCost:2\nTypes:Artifact\nK:Hideaway:3\nK:Hideaway:3\n"
                     "A:AB$ ChangeZone | Cost$ T | Defined$ ExiledWith | Origin$ Exile | Destination$ Hand\n"},
    {"digrecord", "Name:Test Dig Record\nManaCost:U\nTypes:Sorcery\n"
                  "A:SP$ Dig | DigNum$ 2 | ChangeNum$ 1 | DestinationZone$ Exile | SubAbility$ DBDelay\n"
                  "SVar:DBDelay:DB$ DelayedTrigger | Mode$ Phase | Phase$ End Of Turn | Execute$ DBReturn\n"
                  "SVar:DBReturn:DB$ ChangeZone | Defined$ ExiledWith | Origin$ Exile | Destination$ Hand\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 3; ++i) {
        deck.addCard("Test Hideaway", "main");
        deck.addCard("Test Hideaway Two", "main");
        deck.addCard("Test Dig Record", "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8HideawayTest : public ::testing::Test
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

    /// Enters a card from hand onto the battlefield by a move, as a client would, and returns it.
    Server_Card *enter(Server_Player *player, const QString &name)
    {
        Server_Card *card = put(player, name, ZoneNames::HAND);
        if (!card) {
            return nullptr;
        }
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        return player->getZones().value(ZoneNames::TABLE)->getCard(card->getId());
    }

    static void die(Server_Player *player, const Server_Card *card)
    {
        GameCommand command;
        auto *move = command.MutableExtension(Command_MoveCard::ext);
        move->set_start_player_id(player->getPlayerId());
        move->set_start_zone(ZoneNames::TABLE);
        move->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        move->set_target_player_id(player->getPlayerId());
        move->set_target_zone(ZoneNames::GRAVE);
        move->set_x(0);
        move->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
    }

    static Server_Card *offerOn(Server_Player *player)
    {
        for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode
    answer(Server_Player *player, unsigned promptId, std::initializer_list<unsigned> options, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (unsigned o : options) {
            cmd.add_option(o);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static Event_PromptRequest requestOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext)) {
                return event.GetExtension(Event_PromptRequest::ext);
            }
        }
        return {};
    }

    static QList<int> ids(const Server_CardZone *zone)
    {
        QList<int> result;
        for (const Server_Card *card : zone->getCards()) {
            result.append(card->getId());
        }
        return result;
    }

    static QList<int> library(Server_Player *player)
    {
        return ids(player->getZones().value(ZoneNames::DECK));
    }

    /// Resolves the offered Hideaway trigger, answering the Dig pick with @p option. Returns the created record's
    /// exiled card, or nullptr.
    Server_Card *digFromHideaway(Server_Player *player, unsigned option)
    {
        Server_Card *offer = offerOn(player);
        EXPECT_NE(offer, nullptr);
        if (!offer) {
            return nullptr;
        }
        GameEventStorage ges;
        EXPECT_EQ(resolve(player, offer, ges), Response::RespOk);
        const Event_PromptRequest pick = requestOf(ges);
        EXPECT_EQ(pick.prompt().kind(), ServerInfo_Prompt::PICK_CARDS);
        EXPECT_EQ(pick.prompt().max(), 1u);
        GameEventStorage done;
        EXPECT_EQ(answer(player, pick.prompt().prompt_id(), {option}, done), Response::RespOk);
        const Event_PromptRequest next = requestOf(done);
        EXPECT_FALSE(next.has_prompt()) << "a second prompt was opened: kind " << int(next.prompt().kind()) << " "
                                        << next.prompt().text();
        Server_CardZone *exile = player->getZones().value(ZoneNames::EXILE);
        return exile->getCards().isEmpty() ? nullptr : exile->getCards().first();
    }
};

/// The exiled-with records the game holds, as (source card id, remembered cards).
QList<QPair<int, QList<const Server_Card *>>> recordsOf(const Server_Game *game)
{
    QList<QPair<int, QList<const Server_Card *>>> result;
    for (const EffectStatic &entry : game->getEffectStatics()) {
        if (!entry.exiledWith) {
            continue;
        }
        QList<const Server_Card *> cards;
        for (const RememberedObject &object : entry.remembered) {
            cards.append(object.card);
        }
        result.append({entry.sourceCardId, cards});
    }
    return result;
}

} // namespace

TEST(T8HideawayScript, ExpandsIntoAnEntersTriggerAndADig)
{
    const rules::CardScript script =
        rules::CardScript::parse(QStringLiteral("Name:Test\nManaCost:2\nTypes:Artifact\nK:Hideaway:4\n"));
    const rules::CardFace &face = script.faces[0];
    ASSERT_EQ(face.triggers.size(), 1);
    EXPECT_EQ(face.triggers[0].api, QStringLiteral("ChangesZone"));
    EXPECT_EQ(face.triggers[0].param(QStringLiteral("Origin")), QStringLiteral("Any"));
    EXPECT_EQ(face.triggers[0].param(QStringLiteral("Destination")), QStringLiteral("Battlefield"));
    EXPECT_EQ(face.triggers[0].param(QStringLiteral("Execute")), QStringLiteral("HideawayDig"));
    const rules::ScriptAbility dig = rules::ScriptAbility::parse(face.svars.value(QStringLiteral("HideawayDig")));
    EXPECT_EQ(dig.api, QStringLiteral("Dig"));
    EXPECT_EQ(dig.param(QStringLiteral("DigNum")), QStringLiteral("4"));
    EXPECT_EQ(dig.param(QStringLiteral("ChangeNum")), QStringLiteral("1"));
    EXPECT_EQ(dig.param(QStringLiteral("DestinationZone")), QStringLiteral("Exile"));
    EXPECT_EQ(dig.param(QStringLiteral("ExileFaceDown")), QStringLiteral("True"));
    EXPECT_EQ(dig.param(QStringLiteral("WithMayLook")), QStringLiteral("True"));
    EXPECT_EQ(dig.param(QStringLiteral("NoReveal")), QStringLiteral("True"));
    EXPECT_EQ(dig.param(QStringLiteral("DestinationZone2")), QStringLiteral("Library"));
    EXPECT_EQ(dig.param(QStringLiteral("LibraryPosition2")), QStringLiteral("-1"));
    EXPECT_EQ(dig.param(QStringLiteral("RestRandomOrder")), QStringLiteral("True"));
}

TEST(T8HideawayScript, TwoHideawayLinesGetTheirOwnTriggersAndDigs)
{
    const rules::CardScript script = rules::CardScript::parse(
        QStringLiteral("Name:Test\nManaCost:2\nTypes:Creature Bear\nPT:2/2\nK:Hideaway:3\nK:Hideaway:3\n"));
    const rules::CardFace &face = script.faces[0];
    ASSERT_EQ(face.triggers.size(), 2);
    EXPECT_EQ(face.triggers[0].param(QStringLiteral("Execute")), QStringLiteral("HideawayDig"));
    EXPECT_EQ(face.triggers[1].param(QStringLiteral("Execute")), QStringLiteral("HideawayDig1"));
    EXPECT_EQ(
        rules::ScriptAbility::parse(face.svars.value(QStringLiteral("HideawayDig"))).param(QStringLiteral("DigNum")),
        QStringLiteral("3"));
    EXPECT_EQ(
        rules::ScriptAbility::parse(face.svars.value(QStringLiteral("HideawayDig1"))).param(QStringLiteral("DigNum")),
        QStringLiteral("3"));
}

TEST(T8HideawayScript, HideawayNIsAutomatedAndXIsNotExpanded)
{
    const rules::FaceSupport support = rules::checkSupport(
        rules::CardScript::parse(QStringLiteral("Name:Test\nManaCost:2\nTypes:Artifact\nK:Hideaway:4\n")).faces[0]);
    ASSERT_FALSE(support.abilities.isEmpty());
    for (const rules::AbilitySupport &ability : support.abilities) {
        EXPECT_TRUE(ability.supported) << ability.source.toStdString() << ": "
                                       << ability.reasons.join(QStringLiteral(",")).toStdString();
    }
    ASSERT_FALSE(support.keywordLines.isEmpty());
    EXPECT_EQ(support.keywordLines.first().family, QStringLiteral("Hideaway"));
    EXPECT_TRUE(support.keywordLines.first().reasons.isEmpty())
        << support.keywordLines.first().reasons.join(",").toStdString();

    const rules::CardScript variable =
        rules::CardScript::parse(QStringLiteral("Name:Test\nManaCost:2\nTypes:Artifact\nK:Hideaway:X\n"));
    EXPECT_TRUE(variable.faces[0].triggers.isEmpty());
    const rules::FaceSupport variableSupport = rules::checkSupport(variable.faces[0]);
    ASSERT_FALSE(variableSupport.keywordLines.isEmpty());
    EXPECT_TRUE(variableSupport.keywordLines.first().reasons.contains(QStringLiteral("keyword:Hideaway.amount")))
        << variableSupport.keywordLines.first().reasons.join(",").toStdString();
}

TEST_F(T8HideawayTest, ExilesOneFaceDownBottomsTheRestAndRecordsItWithTheSource)
{
    startGame();
    Server_Card *permanent = enter(players[0], QStringLiteral("Test Hideaway"));
    ASSERT_NE(permanent, nullptr);
    const QList<int> before = library(players[0]);
    Server_Card *hidden = digFromHideaway(players[0], 0);
    ASSERT_NE(hidden, nullptr);

    Server_CardZone *exile = players[0]->getZones().value(ZoneNames::EXILE);
    ASSERT_EQ(exile->getCards().size(), 1);
    EXPECT_TRUE(hidden->getFaceDown());
    EXPECT_NE(hidden->getId(), before[0]) << "a face-down card is a new object";
    EXPECT_TRUE(hidden->mayLookFaceDown(players[0]->getPlayerId()));
    EXPECT_FALSE(hidden->mayLookFaceDown(players[1]->getPlayerId()));

    const QList<int> after = library(players[0]);
    ASSERT_EQ(after.size(), before.size() - 1) << "only the exiled card leaves the library";
    QList<int> bottom = after.mid(after.size() - 3);
    QList<int> expected{before[1], before[2], before[3]};
    std::sort(bottom.begin(), bottom.end());
    std::sort(expected.begin(), expected.end());
    EXPECT_EQ(bottom, expected);

    const auto records = recordsOf(game);
    ASSERT_EQ(records.size(), 1);
    EXPECT_EQ(records.first().first, permanent->getId());
    EXPECT_EQ(records.first().second, QList<const Server_Card *>{hidden});
}

TEST_F(T8HideawayTest, TwoHideawayTriggersRecordEachExiledCard)
{
    startGame();
    Server_Card *permanent = enter(players[0], QStringLiteral("Test Hideaway Two"));
    ASSERT_NE(permanent, nullptr);
    ASSERT_NE(digFromHideaway(players[0], 0), nullptr);
    ASSERT_NE(digFromHideaway(players[0], 0), nullptr);

    Server_CardZone *exile = players[0]->getZones().value(ZoneNames::EXILE);
    ASSERT_EQ(exile->getCards().size(), 2);
    QList<const Server_Card *> exiled;
    for (const Server_Card *card : exile->getCards()) {
        EXPECT_TRUE(card->getFaceDown());
        exiled.append(card);
    }
    const auto records = recordsOf(game);
    ASSERT_EQ(records.size(), 2) << "one record per Hideaway trigger";
    QList<const Server_Card *> recorded;
    for (const auto &record : records) {
        EXPECT_EQ(record.first, permanent->getId());
        ASSERT_EQ(record.second.size(), 1);
        recorded.append(record.second.first());
    }
    std::sort(exiled.begin(), exiled.end());
    std::sort(recorded.begin(), recorded.end());
    EXPECT_EQ(recorded, exiled);
}

TEST_F(T8HideawayTest, APlainDigExilesAreRecordedForTheSpellsExiledWithLine)
{
    startGame();
    Server_Card *spell = put(players[0], QStringLiteral("Test Dig Record"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const QList<int> before = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest pick = requestOf(ges);
    ASSERT_EQ(pick.prompt().kind(), ServerInfo_Prompt::PICK_CARDS);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], pick.prompt().prompt_id(), {1}, done), Response::RespOk);

    Server_CardZone *exile = players[0]->getZones().value(ZoneNames::EXILE);
    ASSERT_EQ(exile->getCards().size(), 1);
    Server_Card *exiled = exile->getCards().first();
    EXPECT_FALSE(exiled->getFaceDown());
    const auto records = recordsOf(game);
    ASSERT_EQ(records.size(), 1);
    EXPECT_EQ(records.first().first, spell->getId());
    ASSERT_EQ(records.first().second.size(), 1);
    EXPECT_EQ(records.first().second.first(), exiled);

    // The spell's delayed ExiledWith line finds the record once the end step comes.
    game->setActivePhase(10);
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    GameEventStorage retGes;
    ASSERT_EQ(resolve(players[0], offer, retGes), Response::RespOk);
    EXPECT_TRUE(exile->getCards().isEmpty());
    EXPECT_NE(players[0]->getZones().value(ZoneNames::HAND)->getCard(before[1]), nullptr);
}

TEST_F(T8HideawayTest, UndoOfTheHideawayDigRestoresTheLibraryAndDropsTheRecord)
{
    startGame();
    Server_Card *permanent = enter(players[0], QStringLiteral("Test Hideaway"));
    ASSERT_NE(permanent, nullptr);
    const QList<int> before = library(players[0]);
    ASSERT_NE(digFromHideaway(players[0], 0), nullptr);
    ASSERT_EQ(recordsOf(game).size(), 1);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(library(players[0]), before);
    EXPECT_TRUE(players[0]->getZones().value(ZoneNames::EXILE)->getCards().isEmpty());
    EXPECT_TRUE(recordsOf(game).isEmpty());
}
