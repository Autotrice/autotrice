/** @file dfc_saga_transform_test.cpp
 *  @brief T5: Double-faced Saga Transformed$ return edges (stolen, counters, hosts): the final chapter of a
 *         double-faced Saga exiles it and returns it transformed, including a Saga whose owner is not its controller,
 *         a back face that enters with counters, and a back face that enters attached to a host. Undo is one unit.
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_gap_recorder.h"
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
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/triggers/chapter.h>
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
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                notices.append(int(event.GetExtension(Event_GameLogNotice::ext).notice_type()));
            }
        }
    }
    void sendProtocolItem(const RoomEvent &) override
    {
    }
    QList<int> notices;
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

// The final chapter exiles the Saga itself (remembering it) and the next link returns it transformed. The four
// variants differ only in what the return link says: nothing, GainControl$ True, counters, or a host.
#define SAGA_HEAD(name, returnLine)                                                                                    \
    "Name:" name "\nManaCost:2 G\nTypes:Enchantment Saga\nK:Chapter:2:DBOne,DBTurn\n"                                  \
    "SVar:DBOne:DB$ GainLife | LifeAmount$ 1\n"                                                                        \
    "SVar:DBTurn:DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | RememberChanged$ True | "                 \
    "SubAbility$ DBReturn\n"                                                                                           \
    "SVar:DBReturn:DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ Battlefield | " returnLine "\n" \
    "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"ownerreturn", SAGA_HEAD("Test Owner Return Saga",
                              "Transformed$ True | SubAbility$ DBCleanup") "AlternateMode:DoubleFaced\n"
                                                                           "\nALTERNATE\n\n"
                                                                           "Name:Test Owner Beast\nManaCost:no cost\n"
                                                                           "Colors:green\n"
                                                                           "Types:Enchantment Creature Beast\n"
                                                                           "PT:3/3\n"},
    {"gaincontrolreturn",
     SAGA_HEAD("Test Gain Control Saga",
               "Transformed$ True | GainControl$ True | SubAbility$ DBCleanup") "AlternateMode:DoubleFaced\n"
                                                                                "\nALTERNATE\n\n"
                                                                                "Name:Test Taken Beast\nManaCost:no "
                                                                                "cost\nColors:green\nTypes:Enchantment "
                                                                                "Creature Beast\nPT:3/3\n"},
    {"counterreturn", SAGA_HEAD("Test Counter Saga",
                                "Transformed$ True | WithCountersType$ FINALITY | WithCountersAmount$ 2 | SubAbility$ "
                                "DBCleanup") "AlternateMode:DoubleFaced\n"
                                             "\nALTERNATE\n\n"
                                             "Name:Test Counter Beast\nManaCost:no "
                                             "cost\nColors:green\nTypes:Enchantment Creature Beast\nPT:3/3\n"},
    {"aurareturn",
     "Name:Test Haunting Saga\nManaCost:2 G\nTypes:Enchantment Saga\nK:Chapter:2:DBOne,DBTarget\n"
     "SVar:DBOne:DB$ GainLife | LifeAmount$ 1\n"
     "SVar:DBTarget:DB$ TargetOnly | ValidTgts$ Creature | SubAbility$ DBExile\n"
     "SVar:DBExile:DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | RememberChanged$ True | "
     "SubAbility$ DBReturn\n"
     "SVar:DBReturn:DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ Battlefield | "
     "Transformed$ True | AttachedTo$ ParentTarget | SubAbility$ DBCleanup\n"
     "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
     "AlternateMode:DoubleFaced\n"
     "\nALTERNATE\n\n"
     "Name:Test Haunting Spirit\nManaCost:no cost\nColors:black\nTypes:Enchantment Aura\nK:Enchant:Creature\n"},
    {"cursereturn",
     "Name:Test Curse Saga\nManaCost:2 B\nTypes:Enchantment Saga\nK:Chapter:2:DBOne,DBTarget\n"
     "SVar:DBOne:DB$ GainLife | LifeAmount$ 1\n"
     "SVar:DBTarget:DB$ TargetOnly | ValidTgts$ Opponent | SubAbility$ DBExile\n"
     "SVar:DBExile:DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | RememberChanged$ True | "
     "SubAbility$ DBReturn\n"
     "SVar:DBReturn:DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ Battlefield | "
     "Transformed$ True | AttachedToPlayer$ ParentTarget | SubAbility$ DBCleanup\n"
     "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
     "AlternateMode:DoubleFaced\n"
     "\nALTERNATE\n\n"
     "Name:Test Curse Spirit\nManaCost:no cost\nColors:black\nTypes:Enchantment Aura Curse\nK:Enchant:Player\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Owner Return Saga", "Test Gain Control Saga", "Test Counter Saga",
                             "Test Haunting Saga", "Test Curse Saga"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DfcSagaTransformTest : public ::testing::Test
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
        server.library.addScript("forest", "Name:Forest\nTypes:Basic Land Forest\n");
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

    void startGame(bool automate = true)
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
                          .automateCardEffects = automate};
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

    /// Puts the first card called @p name from @p player's library onto @p player's battlefield through the real
    /// command path (so entry triggers are offered).
    Server_Card *enter(Server_Player *player, const QString &name)
    {
        int cardId = -1;
        const QList<Server_Card *> deck = zone(player, ZoneNames::DECK)->getCards();
        for (int i = 0; i < deck.size() && cardId < 0; ++i) {
            if (deck[i]->getName() == name) {
                cardId = i;
            }
        }
        EXPECT_GE(cardId, 0) << name.toStdString();
        if (cardId < 0) {
            return nullptr;
        }
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::DECK);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(cardId);
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        ges.sendToGame(game);
        for (Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
            if (card->getName() == name && !card->isOfferedTrigger()) {
                return card;
            }
        }
        ADD_FAILURE() << "not on the battlefield: " << name.toStdString();
        return nullptr;
    }

    /// Moves @p card from @p from's battlefield to @p to's battlefield (a control change).
    Response::ResponseCode steal(Server_Player *from, Server_Player *to, Server_Card *card)
    {
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        const Response::ResponseCode code =
            from->moveCard(ges, zone(from, ZoneNames::TABLE), {&move}, zone(to, ZoneNames::TABLE), 0, 0);
        ges.sendToGame(game);
        return code;
    }

    Response::ResponseCode setLore(Server_Player *player, Server_Card *card, int value)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetCardCounter::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_counter_type("lore");
        cmd->set_counter_value(value);
        GameEventStorage ges;
        const Response::ResponseCode code = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return code;
    }

    Response::ResponseCode phase(Server_Player *player, int newPhase)
    {
        GameCommand command;
        command.MutableExtension(Command_SetActivePhase::ext)->set_phase(newPhase);
        GameEventStorage ges;
        passAsJudge(command, ges);
        const Response::ResponseCode code = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return code;
    }

    /// Resolves @p token through the command path; returns the prompt it asked (0 when none).
    unsigned resolveAsking(Server_Player *player, Server_Card *token)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(token->getId());
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        ges.sendToGame(game);
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext) &&
                !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
                lastPrompt = event.GetExtension(Event_PromptRequest::ext).prompt();
                return lastPrompt.prompt_id();
            }
        }
        return 0;
    }

    Response::ResponseCode resolve(Server_Player *player, Server_Card *token)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(token ? token->getId() : 12345);
        GameEventStorage ges;
        const Response::ResponseCode code = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return code;
    }

    Response::ResponseCode answer(Server_Player *player, unsigned promptId, unsigned option)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(promptId);
        cmd->add_option(option);
        GameEventStorage ges;
        const Response::ResponseCode code = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return code;
    }

    Response::ResponseCode undo(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        GameEventStorage ges;
        const Response::ResponseCode code = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return code;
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

    /// The chapter @p chapter (0 is chapter I) offered to @p player, or null.
    static Server_Card *chapterOffer(Server_Player *player, int chapter)
    {
        for (Server_Card *token : offers(player)) {
            if (token->getOfferedTrigger() == rules::kChapterOfferBase + chapter) {
                return token;
            }
        }
        return nullptr;
    }

    static int lore(const Server_Card *card)
    {
        return card->getCounter(Server_Card::canonicalCounterId(QStringLiteral("lore")));
    }

    static int counterNamed(const Server_Card *card, const char *name)
    {
        const QMap<int, int> counters = card->getCounters();
        for (auto it = counters.cbegin(); it != counters.cend(); ++it) {
            if (card->getCounterType(it.key()).compare(QLatin1String(name), Qt::CaseInsensitive) == 0) {
                return it.value();
            }
        }
        return 0;
    }

    int noticeCount(int ui, Event_GameLogNotice::NoticeType type) const
    {
        return int(uis[ui]->notices.count(int(type)));
    }

    ServerInfo_Prompt lastPrompt;
};

/// The support side reads a remembered transformed return with a host; other host shapes stay manual.
TEST(DfcSagaTransformSupport, RememberedReturnWithAHost)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    const QString base = QStringLiteral("DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ "
                                        "Battlefield | Transformed$ True | ");
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(base + QStringLiteral("AttachedTo$ ParentTarget"))), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(base + QStringLiteral("AttachedTo$ TriggeredCardLKICopy"))),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(base + QStringLiteral("AttachedToPlayer$ ParentTarget"))),
              QStringList{});
    // Positive control: the plain transformed return.
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(base + QStringLiteral("SubAbility$ DBCleanup"))), QStringList{});
    // Still manual: an unnamed host, a host without Transformed, and both host params at once.
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse(base + QStringLiteral("AttachedTo$ ChosenCard"))).isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse(QStringLiteral(
                                      "DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ "
                                      "Battlefield | AttachedTo$ ParentTarget")))
                     .isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse(base + QStringLiteral("AttachedTo$ ParentTarget | "
                                                                             "AttachedToPlayer$ ParentTarget")))
                     .isEmpty());
}

/// The final chapter of a Saga owned by A but controlled by B returns the back face under its owner's control: a card
/// that changes zones is a new object controlled by its owner (CR 400.7, 110.2a) unless the effect says otherwise.
TEST_F(DfcSagaTransformTest, AStolenSagaReturnsTransformedUnderItsOwnersControl)
{
    startGame();
    Server_Card *saga = enter(players[0], "Test Owner Return Saga");
    ASSERT_NE(saga, nullptr);
    for (Server_Card *token : offers(players[0])) { // chapter I
        zone(players[0], ZoneNames::STACK)->removeCard(token);
    }
    ASSERT_EQ(steal(players[0], players[1], saga), Response::RespOk);
    ASSERT_TRUE(zone(players[1], ZoneNames::TABLE)->getCards().contains(saga));
    ASSERT_EQ(setLore(players[1], saga, 2), Response::RespOk);
    Server_Card *chapter = chapterOffer(players[1], 1);
    ASSERT_NE(chapter, nullptr);
    ASSERT_EQ(resolve(players[1], chapter), Response::RespOk);

    EXPECT_TRUE(zone(players[0], ZoneNames::EXILE)->getCards().isEmpty());
    ASSERT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1);
    Server_Card *entered = zone(players[0], ZoneNames::TABLE)->getCards().first();
    EXPECT_EQ(entered->getActiveFace(), QStringLiteral("Test Owner Beast"));
    EXPECT_TRUE(zone(players[1], ZoneNames::TABLE)->getCards().isEmpty());
}

/// GainControl$ True is the exception: the chapter's controller (B) controls the returned back face.
TEST_F(DfcSagaTransformTest, AStolenSagaWithGainControlReturnsUnderTheCastersControl)
{
    startGame();
    Server_Card *saga = enter(players[0], "Test Gain Control Saga");
    ASSERT_NE(saga, nullptr);
    for (Server_Card *token : offers(players[0])) {
        zone(players[0], ZoneNames::STACK)->removeCard(token);
    }
    ASSERT_EQ(steal(players[0], players[1], saga), Response::RespOk);
    ASSERT_EQ(setLore(players[1], saga, 2), Response::RespOk);
    Server_Card *chapter = chapterOffer(players[1], 1);
    ASSERT_NE(chapter, nullptr);
    ASSERT_EQ(resolve(players[1], chapter), Response::RespOk);

    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().isEmpty());
    ASSERT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().first()->getActiveFace(),
              QStringLiteral("Test Taken Beast"));
}

/// Undo of a stolen Saga's final chapter puts the front face back under the thief's control with its lore counters.
TEST_F(DfcSagaTransformTest, UndoRestoresTheStolenSagaToItsController)
{
    startGame();
    Server_Card *saga = enter(players[0], "Test Owner Return Saga");
    ASSERT_NE(saga, nullptr);
    for (Server_Card *token : offers(players[0])) {
        zone(players[0], ZoneNames::STACK)->removeCard(token);
    }
    ASSERT_EQ(steal(players[0], players[1], saga), Response::RespOk);
    ASSERT_EQ(setLore(players[1], saga, 2), Response::RespOk);
    Server_Card *chapter = chapterOffer(players[1], 1);
    ASSERT_NE(chapter, nullptr);
    ASSERT_EQ(resolve(players[1], chapter), Response::RespOk);
    ASSERT_EQ(undo(players[1]), Response::RespOk);

    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().isEmpty());
    ASSERT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 1);
    Server_Card *back = zone(players[1], ZoneNames::TABLE)->getCards().first();
    EXPECT_TRUE(back->getActiveFace().isEmpty());
    EXPECT_EQ(lore(back), 2);
    EXPECT_TRUE(zone(players[0], ZoneNames::EXILE)->getCards().isEmpty());
}

/// A back face returned transformed enters with the counters the return link names.
TEST_F(DfcSagaTransformTest, AReturnedBackFaceEntersWithTheNamedCounters)
{
    startGame();
    Server_Card *saga = enter(players[0], "Test Counter Saga");
    ASSERT_NE(saga, nullptr);
    ASSERT_EQ(setLore(players[0], saga, 2), Response::RespOk);
    Server_Card *chapter = chapterOffer(players[0], 1);
    ASSERT_NE(chapter, nullptr);
    ASSERT_EQ(resolve(players[0], chapter), Response::RespOk);
    ASSERT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1);
    Server_Card *entered = zone(players[0], ZoneNames::TABLE)->getCards().first();
    EXPECT_EQ(entered->getActiveFace(), QStringLiteral("Test Counter Beast"));
    EXPECT_EQ(counterNamed(entered, "FINALITY"), 2);
    // Undo takes the counters with the back face, keeping only the Saga's lore counters.
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    ASSERT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1);
    Server_Card *back = zone(players[0], ZoneNames::TABLE)->getCards().first();
    EXPECT_EQ(counterNamed(back, "FINALITY"), 0);
    EXPECT_EQ(lore(back), 2);
}

/// A back face that is an Aura returns transformed attached to the chapter's target.
TEST_F(DfcSagaTransformTest, AReturnedAuraBackFaceAttachesToTheChaptersTarget)
{
    startGame();
    Server_Card *host = enter(players[1], "Test Bear");
    ASSERT_NE(host, nullptr);
    Server_Card *saga = enter(players[0], "Test Haunting Saga");
    ASSERT_NE(saga, nullptr);
    ASSERT_EQ(setLore(players[0], saga, 2), Response::RespOk);
    Server_Card *chapter = chapterOffer(players[0], 1);
    ASSERT_NE(chapter, nullptr);
    ASSERT_NE(resolveAsking(players[0], chapter), 0u); // asks for its target: nothing moves before the answer
    ASSERT_EQ(zone(players[0], ZoneNames::TABLE)->getCard(saga->getId()), saga);
    ASSERT_EQ(lastPrompt.options_size(), 1);
    ASSERT_EQ(answer(players[0], lastPrompt.prompt_id(), 0), Response::RespOk) << lastPrompt.ShortDebugString();

    ASSERT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1);
    Server_Card *entered = zone(players[0], ZoneNames::TABLE)->getCards().first();
    EXPECT_EQ(entered->getActiveFace(), QStringLiteral("Test Haunting Spirit"));
    EXPECT_EQ(entered->getParentCard(), host);
    // One undo unit: the Saga is back, the Aura is gone and the host is untouched.
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_EQ(host->getZone()->getName(), QString(ZoneNames::TABLE));
    EXPECT_TRUE(host->getAttachedCards().isEmpty());
    ASSERT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().first()->getActiveFace().isEmpty());
}

/// A back face that is a Curse returns transformed attached to the player the chapter targeted.
TEST_F(DfcSagaTransformTest, AReturnedCurseBackFaceAttachesToTheChaptersPlayerTarget)
{
    startGame();
    Server_Card *saga = enter(players[0], "Test Curse Saga");
    ASSERT_NE(saga, nullptr);
    ASSERT_EQ(setLore(players[0], saga, 2), Response::RespOk);
    Server_Card *chapter = chapterOffer(players[0], 1);
    ASSERT_NE(chapter, nullptr);
    ASSERT_NE(resolveAsking(players[0], chapter), 0u);
    int option = -1;
    for (int i = 0; i < lastPrompt.options_size(); ++i) {
        if (lastPrompt.options(i).player_id() == players[1]->getPlayerId()) {
            option = i;
        }
    }
    ASSERT_GE(option, 0);
    ASSERT_EQ(answer(players[0], lastPrompt.prompt_id(), option), Response::RespOk);

    ASSERT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1);
    Server_Card *entered = zone(players[0], ZoneNames::TABLE)->getCards().first();
    EXPECT_EQ(entered->getActiveFace(), QStringLiteral("Test Curse Spirit"));
    EXPECT_EQ(entered->getEnchantedPlayerId(), players[1]->getPlayerId());
    // Undo takes the attachment with the back face.
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    ASSERT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1);
    Server_Card *back = zone(players[0], ZoneNames::TABLE)->getCards().first();
    EXPECT_TRUE(back->getActiveFace().isEmpty());
    EXPECT_EQ(back->getEnchantedPlayerId(), -1);
}

/// A chapter offer waiting on another player's stack (the Saga changed controller) keeps the sacrifice notice away.
TEST_F(DfcSagaTransformTest, AStolenSagaWithAPendingChapterIsNotAdvisedToBeSacrificed)
{
    startGame();
    Server_Card *saga = enter(players[0], "Test Owner Return Saga");
    ASSERT_NE(saga, nullptr);
    for (Server_Card *token : offers(players[0])) {
        zone(players[0], ZoneNames::STACK)->removeCard(token);
    }
    ASSERT_EQ(setLore(players[0], saga, 2), Response::RespOk);
    ASSERT_NE(chapterOffer(players[0], 1), nullptr); // chapter II waits on A's stack
    ASSERT_EQ(steal(players[0], players[1], saga), Response::RespOk);
    ASSERT_EQ(phase(players[0], 1), Response::RespOk); // any command runs the advisory SBA pass
    EXPECT_EQ(noticeCount(1, Event_GameLogNotice::SBA_SAGA_SACRIFICE), 0);
}

/// A copy (or face-down card) is refused by hand and the refusal is recorded, not resolved half-way.
TEST_F(DfcSagaTransformTest, ACopySagaIsRefusedAndLogged)
{
    startGame();
    Server_Card *saga = enter(players[0], "Test Owner Return Saga");
    ASSERT_NE(saga, nullptr);
    ASSERT_EQ(setLore(players[0], saga, 2), Response::RespOk);
    Server_Card *chapter = chapterOffer(players[0], 1);
    ASSERT_NE(chapter, nullptr);
    saga->setCopyOf("Test Bear");
    const int gapsBefore = game->gapRecorder().total();
    EXPECT_NE(resolve(players[0], chapter), Response::RespOk);
    EXPECT_GT(game->gapRecorder().total(), gapsBefore);
    EXPECT_EQ(saga->getZone(), zone(players[0], ZoneNames::TABLE));
    EXPECT_TRUE(zone(players[0], ZoneNames::EXILE)->getCards().isEmpty());
}

/// With automation off the chapter is not offered, and the Saga is not returned.
TEST_F(DfcSagaTransformTest, WithAutomationOffNothingIsOfferedOrReturned)
{
    startGame(false);
    Server_Card *saga = enter(players[0], "Test Owner Return Saga");
    ASSERT_NE(saga, nullptr);
    ASSERT_EQ(setLore(players[0], saga, 2), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
    EXPECT_EQ(saga->getZone(), zone(players[0], ZoneNames::TABLE));
    EXPECT_TRUE(saga->getActiveFace().isEmpty());
}

} // namespace
