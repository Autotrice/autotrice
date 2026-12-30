/** @file top_card_prompt_privacy_test.cpp
 *  @brief #3761: a "you may" question about a card only one player has looked at (the top of their library) names the
 *         card to that player alone. An opponent, a spectator and anyone who reconnects or joins while it is open get
 *         the neutral text. Made-up cards.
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
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/event_game_state_changed.pb.h>
#include <libcockatrice/protocol/pb/event_leave.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_event.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/server_message.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

const char *const kSecret = "Test Secret Sorcery";
const char *const kNeutral = "Making a choice that depends on hidden cards";

class LowestRng : public RNG_Abstract
{
public:
    unsigned int rand(int min, int) override
    {
        return static_cast<unsigned int>(min);
    }
};

/// Keeps what one client was sent: every event, and the questions among them.
class RecordingUserInterface : public Server_AbstractUserInterface
{
public:
    RecordingUserInterface(Server *_server, const ServerInfo_User &_userInfo) : Server_AbstractUserInterface(_server)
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
            seen += event.SerializeAsString();
            if (event.HasExtension(Event_PromptRequest::ext)) {
                prompts.append(event.GetExtension(Event_PromptRequest::ext).prompt());
            }
        }
    }
    void sendProtocolItem(const RoomEvent &) override
    {
    }
    [[nodiscard]] bool saw(const std::string &text) const
    {
        return seen.find(text) != std::string::npos;
    }
    std::string seen;
    QList<ServerInfo_Prompt> prompts;
};

class ScriptedServer : public FakeServer
{
public:
    using Server::addRoom;
    rules::CardScriptLibrary library;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

const char *kScripts[][2] = {
    {"secret", "Name:Test Secret Sorcery\nManaCost:U\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 1\n"},
    {"plains", "Name:Test Plains\nTypes:Basic Land Plains\n"},
    // Galvanoth: a private look, then "you may cast it".
    {"look_cast", "Name:Test Look Cast\nManaCost:U\nTypes:Sorcery\n"
                  "A:SP$ PeekAndReveal | NoReveal$ True | SubAbility$ DBPlay\n"
                  "SVar:DBPlay:DB$ Play | Defined$ TopOfLibrary | WithoutManaCost$ True | ValidSA$ Spell | "
                  "Optional$ True | ConditionDefined$ TopOfLibrary | ConditionPresent$ Instant,Sorcery\n"},
    // Doors of Durin and others: a private look, then "you may reveal it".
    {"look_reveal", "Name:Test Look Reveal\nManaCost:0\nTypes:Sorcery\n"
                    "A:SP$ Dig | DigNum$ 1 | RevealOptional$ True | RememberRevealed$ True | "
                    "ChangeValid$ Land.Basic+IsRemembered | ChangeNum$ All | DestinationZone$ Battlefield | "
                    "DestinationZone2$ Library | LibraryPosition2$ 0\n"},
    // Kinship: a private look, then "you may reveal it" with "yes" offered only when the card matches.
    {"look_kinship", "Name:Test Look Kinship\nManaCost:U\nTypes:Sorcery\n"
                     "A:SP$ PeekAndReveal | RevealValid$ Sorcery | RevealOptional$ True\n"},
};

class TopCardPromptPrivacyTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room *room = nullptr; ///< the server owns it; a returning player's game is looked up through it
    ServerInfo_User users[3];
    RecordingUserInterface *uis[3] = {}; ///< the player who looks, an opponent, a spectator
    Server_Game *game = nullptr;
    Server_Player *me = nullptr;
    Server_Player *opponent = nullptr;

    void SetUp() override
    {
        rng = &testRng;
        room = new Server_Room(0, 0, "", "", "", "", false, "", {}, &server);
        server.addRoom(room);
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        for (int i = 0; i < 3; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new RecordingUserInterface(&server, users[i]);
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
                          .spectatorsAllowed = true,
                          .spectatorsNeedPassword = false,
                          .spectatorsCanTalk = false,
                          .spectatorsSeeEverything = false,
                          .startingLifeTotal = 40,
                          .shareDecklistsOnLoad = false,
                          .shufflePlayers = false,
                          .commanderRules = false,
                          .automateCardEffects = true};
        game = new Server_Game(config, room);
        room->addGame(game);
        ResponseContainer rc(0);
        game->addPlayer(uis[0], rc, GameRoleInfo{}, false);
        game->addPlayer(uis[1], rc, GameRoleInfo{}, false);
        game->addPlayer(uis[2], rc, GameRoleInfo{.isJudge = false, .isSpectator = true}, false);
        const auto all = game->getPlayers();
        me = qobject_cast<Server_Player *>(all.value(0));
        opponent = qobject_cast<Server_Player *>(all.value(1));
        ASSERT_NE(me, nullptr);
        ASSERT_NE(opponent, nullptr);
        for (Server_Player *player : {me, opponent}) {
            DeckList deck;
            for (const char *name : {kSecret, "Test Look Cast", "Test Look Reveal", "Test Look Kinship"}) {
                deck.addCard(name, "main");
            }
            for (int i = 0; i < 20; ++i) {
                deck.addCard("Test Plains", "main");
            }
            Command_DeckSelect cmd;
            cmd.set_deck(deck.writeToString_Native().toStdString());
            GameEventStorage ges;
            ASSERT_EQ(player->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            player->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
    }

    /// Moves my card called @p name from my hand or library to the front of @p to. Nobody is told.
    Server_Card *place(const char *name, const char *to)
    {
        if (QLatin1String(to) == QLatin1String(ZoneNames::DECK)) {
            place(name, ZoneNames::HAND); // so a card already in the library goes to its top
        }
        for (const char *fromName : {ZoneNames::HAND, ZoneNames::DECK}) {
            if (QLatin1String(fromName) == QLatin1String(to)) {
                continue;
            }
            Server_CardZone *from = me->getZones().value(fromName);
            const QList<Server_Card *> cards = from->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == QLatin1String(name)) {
                    CardToMove move;
                    // A library is addressed by position, a hand by card id.
                    move.set_card_id(from->getName() == QLatin1String(ZoneNames::DECK) ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(me->moveCard(ges, from, {&move}, me->getZones().value(to), 0, 0), Response::RespOk);
                    return cards[i];
                }
            }
        }
        if (QLatin1String(to) != QLatin1String(ZoneNames::HAND)) { // else it is in the hand already
            ADD_FAILURE() << "no " << name;
        }
        return nullptr;
    }

    /// Resolves @p spell with @p top on top of my library and closes the "look at the top card" question if there is
    /// one, so the "you may" is open. Clears what was recorded first.
    void openMay(const char *spell, const char *top, bool looksFirst)
    {
        place(top, ZoneNames::DECK);
        Server_Card *card = place(spell, ZoneNames::STACK);
        ASSERT_NE(card, nullptr);
        ASSERT_EQ(me->getZones().value(ZoneNames::DECK)->getCards().first()->getName(), QLatin1String(top));
        for (auto *ui : uis) {
            ui->seen.clear();
            ui->prompts.clear();
        }
        Command_ResolveCard resolve;
        resolve.set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(me->cmdResolveCard(resolve, rc, ges), Response::RespOk);
        ges.sendToGame(game);
        if (looksFirst) {
            ASSERT_EQ(uis[0]->prompts.size(), 1);
            answer({});
        }
    }

    /// Answers the question I was sent last.
    void answer(const QList<int> &options)
    {
        ASSERT_FALSE(uis[0]->prompts.isEmpty());
        Command_PromptResponse cmd;
        cmd.set_prompt_id(uis[0]->prompts.last().prompt_id());
        for (int option : options) {
            cmd.add_option(option);
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(me->cmdPromptResponse(cmd, rc, ges), Response::RespOk);
        ges.sendToGame(game);
    }

    /// The opponent and the spectator were asked nothing that says more than the neutral text, and heard no name.
    void expectOthersKnowNothing(int prompts)
    {
        for (int i : {1, 2}) {
            SCOPED_TRACE(i == 1 ? "opponent" : "spectator");
            EXPECT_EQ(uis[i]->prompts.size(), prompts);
            for (const ServerInfo_Prompt &prompt : uis[i]->prompts) {
                EXPECT_EQ(prompt.text(), kNeutral);
                EXPECT_EQ(prompt.options_size(), 0);
                EXPECT_FALSE(prompt.has_total());
            }
            EXPECT_FALSE(uis[i]->saw(kSecret));
        }
    }

    /// The open question in the game state that a join or a reconnect put into @p rc.
    static ServerInfo_Prompt promptInState(const ResponseContainer &rc)
    {
        for (const auto &item : rc.getPostResponseQueue()) {
            if (item.first != ServerMessage::GAME_EVENT_CONTAINER) {
                continue;
            }
            for (const GameEvent &event : static_cast<const GameEventContainer *>(item.second)->event_list()) {
                if (event.HasExtension(Event_GameStateChanged::ext) &&
                    event.GetExtension(Event_GameStateChanged::ext).has_pending_prompt()) {
                    return event.GetExtension(Event_GameStateChanged::ext).pending_prompt();
                }
            }
        }
        ADD_FAILURE() << "no open question in the game state";
        return {};
    }
};

TEST_F(TopCardPromptPrivacyTest, OnlyThePlayerWhoLookedReadsTheNameInTheCastQuestion)
{
    openMay("Test Look Cast", kSecret, true);
    ASSERT_EQ(uis[0]->prompts.size(), 2);
    EXPECT_EQ(uis[0]->prompts.last().text(), "Cast Test Secret Sorcery without paying its mana cost?");
    EXPECT_EQ(uis[0]->prompts.last().options_size(), 2);
    expectOthersKnowNothing(2);

    // "No": nothing says afterwards which card it was either.
    answer({1});
    EXPECT_EQ(me->getZones().value(ZoneNames::DECK)->getCards().first()->getName(), QLatin1String(kSecret));
    expectOthersKnowNothing(2);
}

TEST_F(TopCardPromptPrivacyTest, ACastCardIsPublic)
{
    openMay("Test Look Cast", kSecret, true);
    expectOthersKnowNothing(2);
    answer({0});
    EXPECT_TRUE(uis[1]->saw(kSecret));
    EXPECT_TRUE(uis[2]->saw(kSecret));
}

TEST_F(TopCardPromptPrivacyTest, AReconnectOrALateSpectatorGetsTheNeutralText)
{
    openMay("Test Look Cast", kSecret, true);

    opponent->disconnectClient(uis[1]);
    RecordingUserInterface opponentBack(&server, users[1]);
    ResponseContainer opponentRc(1);
    opponentBack.joinPersistentGames(opponentRc);
    EXPECT_EQ(promptInState(opponentRc).text(), kNeutral);
    EXPECT_EQ(promptInState(opponentRc).options_size(), 0);

    ServerInfo_User lateUser;
    lateUser.set_name("Late");
    lateUser.set_user_level(ServerInfo_User::IsRegistered);
    RecordingUserInterface lateUi(&server, lateUser);
    ResponseContainer lateRc(2);
    game->addPlayer(&lateUi, lateRc, GameRoleInfo{.isJudge = false, .isSpectator = true}, false);
    EXPECT_EQ(promptInState(lateRc).text(), kNeutral);

    // The player who is asked still gets the whole question back.
    me->disconnectClient(uis[0]);
    RecordingUserInterface meBack(&server, users[0]);
    ResponseContainer meRc(3);
    meBack.joinPersistentGames(meRc);
    EXPECT_EQ(promptInState(meRc).text(), "Cast Test Secret Sorcery without paying its mana cost?");
    EXPECT_EQ(promptInState(meRc).options_size(), 2);

    me->disconnectClient(&meBack);
    opponent->disconnectClient(&opponentBack);
    Server_AbstractParticipant *late = nullptr;
    for (auto *participant : game->getParticipants()) {
        if (participant->isSpectator() && participant->getUserInterface() == &lateUi) {
            late = participant;
        }
    }
    ASSERT_NE(late, nullptr);
    game->removeParticipant(late, Event_Leave::OTHER);
}

TEST_F(TopCardPromptPrivacyTest, OnlyThePlayerWhoLookedReadsTheNameInTheRevealQuestion)
{
    openMay("Test Look Reveal", kSecret, false);
    ASSERT_EQ(uis[0]->prompts.size(), 1);
    EXPECT_EQ(uis[0]->prompts.last().text(), "Reveal Test Secret Sorcery?");
    expectOthersKnowNothing(1);
}

TEST_F(TopCardPromptPrivacyTest, TheKinshipQuestionLooksTheSameWhetherOrNotTheCardMatches)
{
    openMay("Test Look Kinship", kSecret, true);
    ASSERT_EQ(uis[0]->prompts.size(), 2);
    EXPECT_EQ(uis[0]->prompts.last().options_size(), 2);
    expectOthersKnowNothing(2);
}

TEST_F(TopCardPromptPrivacyTest, TheKinshipQuestionHidesThatNothingMatches)
{
    openMay("Test Look Kinship", "Test Plains", true);
    ASSERT_EQ(uis[0]->prompts.size(), 2);
    EXPECT_EQ(uis[0]->prompts.last().options_size(), 1);
    expectOthersKnowNothing(2);
}

} // namespace
