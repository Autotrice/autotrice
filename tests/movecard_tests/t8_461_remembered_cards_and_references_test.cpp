/** @file t8_461_remembered_cards_and_references_test.cpp
 *  @brief t8-461 remembered cards and references: a Dig that remembers what it revealed, and the
 *         `IsRemembered` read of that set.
 *         Uses made-up scripts only.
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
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

// The Dig shape of Isolated Watchtower / Doors of Durin: one optional reveal, remembered, then filtered by
// `IsRemembered`.
const char *kWatchtower =
    "Name:Test Watchtower\nManaCost:no cost\nTypes:Artifact\n"
    "A:AB$ Dig | Cost$ 0 | DigNum$ 1 | RevealOptional$ True | RememberRevealed$ True | "
    "ChangeValid$ Land.Basic+IsRemembered | ChangeNum$ All | DestinationZone$ Battlefield | Tapped$ True | "
    "DestinationZone2$ Library | LibraryPosition2$ 0 | SubAbility$ DBCleanup\n"
    "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n";

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"watchtower", kWatchtower},
    {"plains", "Name:Test Plains\nTypes:Basic Land Plains\n"},
    {"tower", "Name:Test Tower\nTypes:Land\n"},
    {"creativity",
     "Name:Test Creativity\nManaCost:0\nTypes:Sorcery\n"
     "A:SP$ Draw | NumCards$ X | ValidTgts$ Player | RememberDrawn$ AllReplaced | SubAbility$ DBDiscard\n"
     "SVar:DBDiscard:DB$ Discard | Defined$ Targeted | Mode$ TgtChoose | NumCards$ Z | SubAbility$ DBCleanup\n"
     "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
     "SVar:X:TargetedPlayer$CardsInHand\nSVar:Y:Remembered$Amount\nSVar:Z:SVar$X/Minus.Y\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Watchtower", "main");
    deck.addCard("Test Creativity", "main");
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Plains", "main");
    }
    for (int i = 0; i < 8; ++i) {
        deck.addCard("Test Tower", "main");
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

Event_PromptRequest requestOf(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext) &&
            item->getRecipients().testFlag(GameEventStorageItem::SendToPrivate)) {
            return event.GetExtension(Event_PromptRequest::ext);
        }
    }
    return {};
}

class T8461RememberedCardsAndReferencesTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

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

    void startGame(bool commander = false, bool automate = true)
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
                          .commanderRules = commander,
                          .automateCardEffects = automate};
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

    /// Puts the first @p name of the library on top, so the Dig reads a known card.
    static bool topOfLibrary(Server_Player *player, const QString &name)
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() != name) {
                continue;
            }
            if (i == 0) {
                return true;
            }
            CardToMove move;
            move.set_card_id(i); // the library addresses cards by position
            GameEventStorage ges;
            return player->moveCard(ges, deck, {&move}, deck, 0, 0) == Response::RespOk;
        }
        return false;
    }

    Server_Card *find(const char *zoneName, const QString &name)
    {
        for (Server_Card *card : zone(players[0], zoneName)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        return nullptr;
    }

    static Response::ResponseCode activate(Server_Player *player, Server_Card *card, int index,
                                           GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        cmd.set_ability_index(index);
        cmd.set_pay_cost(true);
        ResponseContainer rc(0);
        return player->cmdActivateAbility(cmd, rc, ges);
    }

    Server_Card *stackTop()
    {
        const QList<Server_Card *> cards = zone(players[0], ZoneNames::STACK)->getCards();
        return cards.isEmpty() ? nullptr : cards.last();
    }

    /// Moves the first card called @p name from the library to the stack, as a cast spell.
    Server_Card *cast(const QString &name)
    {
        Server_CardZone *deck = zone(players[0], ZoneNames::DECK);
        Server_CardZone *stack = zone(players[0], ZoneNames::STACK);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(players[0]->moveCard(ges, deck, {&move}, stack, 0, 0), Response::RespOk);
                return stack->getCards().last();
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
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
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
};

// --- Support check -----------------------------------------------------------------------------------

TEST(T8461Support, DigRevealOptionalRemembersTheOneCardItShows)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    const auto reasons = [](const char *text) {
        return checkAbilityLink(ScriptAbility::parse(QString::fromUtf8(text)));
    };
    EXPECT_EQ(reasons("SP$ Dig | DigNum$ 1 | RevealOptional$ True | RememberRevealed$ True | "
                      "ChangeValid$ Land.Basic+IsRemembered | ChangeNum$ All | DestinationZone$ Battlefield | "
                      "DestinationZone2$ Library | LibraryPosition2$ 0"),
              QStringList{});
    // More than one looked card: which of them were shown depends on the pick.
    EXPECT_TRUE(reasons("SP$ Dig | DigNum$ 2 | RevealOptional$ True | RememberRevealed$ True")
                    .contains(QStringLiteral("param:Dig.RememberRevealed")));
    // No reveal at all: the shown cards are unknown.
    EXPECT_TRUE(reasons("SP$ Dig | DigNum$ 1 | RememberRevealed$ True")
                    .contains(QStringLiteral("param:Dig.RememberRevealed")));
    // A RevealOptional$ that is not True is its own reason.
    EXPECT_TRUE(reasons("SP$ Dig | DigNum$ 1 | RevealOptional$ False | RememberRevealed$ True")
                    .contains(QStringLiteral("param:Dig.RevealOptional")));
}

TEST(T8461Support, DrawRememberedInAVoteBranchDiscardsAsManyAsDrawn)
{
    const auto reasons = [](const char *text) {
        const rules::CardFace face = rules::CardScript::parse(QString::fromUtf8(text)).faces.value(0);
        return rules::checkSupport(face).abilities.value(0).reasons;
    };
    // Messenger Jays: the quill branch draws its votes and discards that many.
    EXPECT_FALSE(reasons("Name:Test Jays\nManaCost:4 U\nTypes:Creature Bird\nPT:2/1\n"
                         "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                         "Execute$ TrigVote\n"
                         "SVar:TrigVote:DB$ Vote | Defined$ Player | Choices$ DBVoteFeather,DBVoteQuill | "
                         "StoreVoteNum$ True\n"
                         "SVar:DBVoteFeather:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ VoteNum\n"
                         "SVar:DBVoteQuill:DB$ Draw | NumCards$ VoteNum | SubAbility$ DBDiscard | "
                         "RememberDrawn$ AllReplaced\n"
                         "SVar:DBDiscard:DB$ Discard | Defined$ You | NumCards$ X | Mode$ TgtChoose | "
                         "SubAbility$ DBCleanup\n"
                         "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
                         "SVar:X:Remembered$Amount\n")
                         .contains(QStringLiteral("param:Draw.RememberDrawn")));
}

TEST(T8461Support, DrawRememberedLetsTheTargetedPlayerDiscard)
{
    const auto reasons = [](const char *text) {
        const rules::CardFace face = rules::CardScript::parse(QString::fromUtf8(text)).faces.value(0);
        return rules::checkSupport(face).abilities.value(0).reasons;
    };
    // Laquatus's Creativity: the target draws, then that same player discards.
    EXPECT_FALSE(reasons("Name:Test Creativity\nManaCost:4 U\nTypes:Sorcery\n"
                         "A:SP$ Draw | NumCards$ X | ValidTgts$ Player | RememberDrawn$ AllReplaced | "
                         "SubAbility$ DBDiscard\n"
                         "SVar:DBDiscard:DB$ Discard | Defined$ Targeted | Mode$ TgtChoose | NumCards$ Z\n"
                         "SVar:X:TargetedPlayer$CardsInHand\nSVar:Y:Remembered$Amount\nSVar:Z:SVar$X/Minus.Y\n")
                         .contains(QStringLiteral("param:Draw.RememberDrawn")));
    // No player target: Defined$ Targeted names nobody the discard could read.
    EXPECT_TRUE(reasons("Name:Test Draw\nManaCost:U\nTypes:Sorcery\n"
                        "A:SP$ Draw | NumCards$ 1 | RememberDrawn$ AllReplaced | SubAbility$ DBDiscard\n"
                        "SVar:DBDiscard:DB$ Discard | Defined$ Targeted | Mode$ TgtChoose | NumCards$ 1\n")
                    .contains(QStringLiteral("param:Draw.RememberDrawn")));
}

// --- The optional reveal ---

TEST_F(T8461RememberedCardsAndReferencesTest, RevealYesMovesTheBasicLandTappedAndUndoPutsItBack)
{
    startGame();
    Server_Card *tower = put(players[0], "Test Watchtower");
    ASSERT_NE(tower, nullptr);
    ASSERT_TRUE(topOfLibrary(players[0], "Test Plains"));
    Server_CardZone *deck = zone(players[0], ZoneNames::DECK);
    const int deckSize = deck->getCards().size();

    GameEventStorage activated;
    ASSERT_EQ(activate(players[0], tower, 0, activated), Response::RespOk);
    GameEventStorage asked;
    ASSERT_EQ(resolve(players[0], stackTop(), asked), Response::RespOk);
    const Event_PromptRequest reveal = requestOf(asked);
    ASSERT_EQ(reveal.prompt().kind(), ServerInfo_Prompt::CONFIRM);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], reveal.prompt().prompt_id(), {0}, done), Response::RespOk);

    Server_Card *land = find(ZoneNames::TABLE, "Test Plains");
    ASSERT_NE(land, nullptr);
    EXPECT_TRUE(land->getTapped());
    EXPECT_EQ(deck->getCards().size(), deckSize - 1);

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(deck->getCards().size(), deckSize);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCard(land->getId()), nullptr);
}

TEST_F(T8461RememberedCardsAndReferencesTest, RevealNoLeavesTheBasicLandInTheLibrary)
{
    startGame();
    Server_Card *tower = put(players[0], "Test Watchtower");
    ASSERT_NE(tower, nullptr);
    ASSERT_TRUE(topOfLibrary(players[0], "Test Plains"));
    Server_CardZone *deck = zone(players[0], ZoneNames::DECK);
    const int deckSize = deck->getCards().size();

    GameEventStorage activated;
    ASSERT_EQ(activate(players[0], tower, 0, activated), Response::RespOk);
    GameEventStorage asked;
    ASSERT_EQ(resolve(players[0], stackTop(), asked), Response::RespOk);
    const Event_PromptRequest reveal = requestOf(asked);
    ASSERT_EQ(reveal.prompt().kind(), ServerInfo_Prompt::CONFIRM);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], reveal.prompt().prompt_id(), {1}, done), Response::RespOk); // no

    EXPECT_EQ(find(ZoneNames::TABLE, "Test Plains"), nullptr);
    EXPECT_EQ(deck->getCards().size(), deckSize);
}

TEST_F(T8461RememberedCardsAndReferencesTest, RevealedNonbasicLandIsNotMoved)
{
    startGame();
    Server_Card *tower = put(players[0], "Test Watchtower");
    ASSERT_NE(tower, nullptr);
    ASSERT_TRUE(topOfLibrary(players[0], "Test Tower"));
    Server_CardZone *deck = zone(players[0], ZoneNames::DECK);
    const int deckSize = deck->getCards().size();

    GameEventStorage activated;
    ASSERT_EQ(activate(players[0], tower, 0, activated), Response::RespOk);
    GameEventStorage asked;
    ASSERT_EQ(resolve(players[0], stackTop(), asked), Response::RespOk);
    const Event_PromptRequest reveal = requestOf(asked);
    ASSERT_EQ(reveal.prompt().kind(), ServerInfo_Prompt::CONFIRM);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], reveal.prompt().prompt_id(), {0}, done), Response::RespOk); // yes

    // IsRemembered matched the revealed card, but it is not a basic land.
    EXPECT_EQ(find(ZoneNames::TABLE, "Test Tower"), nullptr);
    EXPECT_EQ(deck->getCards().size(), deckSize);
}

// --- The targeted draw whose drawer discards as many as were drawn ---

TEST_F(T8461RememberedCardsAndReferencesTest, TargetPlayerDrawsThenDiscardsAsManyAsDrawn)
{
    startGame();
    Server_Card *spell = cast("Test Creativity");
    ASSERT_NE(spell, nullptr);
    Command_CreateArrow arrow;
    arrow.set_start_player_id(players[0]->getPlayerId());
    arrow.set_start_zone(ZoneNames::STACK);
    arrow.set_start_card_id(spell->getId());
    arrow.set_target_player_id(players[1]->getPlayerId());
    {
        ResponseContainer rc(0);
        GameEventStorage targeted;
        ASSERT_EQ(players[0]->cmdCreateArrow(arrow, rc, targeted), Response::RespOk);
    }
    Server_CardZone *hand = zone(players[1], ZoneNames::HAND);
    Server_CardZone *grave = zone(players[1], ZoneNames::GRAVE);
    // A hand to draw from: five cards moved in by hand (the scaffold's game starts with empty hands).
    while (hand->getCards().size() < 5) {
        Server_CardZone *deck = zone(players[1], ZoneNames::DECK);
        CardToMove move;
        move.set_card_id(0); // the library addresses cards by position
        GameEventStorage seed;
        ASSERT_EQ(players[1]->moveCard(seed, deck, {&move}, hand, 0, 0), Response::RespOk);
    }
    const int handBefore = hand->getCards().size();
    const int graveBefore = grave->getCards().size();
    ASSERT_GT(handBefore, 0);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_EQ(hand->getCards().size(), static_cast<size_t>(handBefore * 2)) << "drew the hand size";
    const PendingResolve *ask = game->getPendingResolve();
    ASSERT_NE(ask, nullptr) << "the discard is asked";
    EXPECT_EQ(ask->spec.kind, PromptSpec::PickCards);
    // X is the hand size as the discard runs (the draw is done), minus the cards it drew.
    EXPECT_EQ(ask->spec.min, handBefore);
    EXPECT_EQ(ask->spec.max, handBefore);
    const unsigned promptId = static_cast<unsigned>(ask->promptId);
    EXPECT_EQ(ask->responderId, players[1]->getPlayerId());

    QList<unsigned> options;
    for (unsigned i = 0; i < static_cast<unsigned>(handBefore); ++i) {
        options.append(i);
    }
    GameEventStorage done;
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (unsigned o : options) {
            cmd.add_option(o);
        }
        ResponseContainer rc(0);
        ASSERT_EQ(players[1]->cmdPromptResponse(cmd, rc, done), Response::RespOk);
    }
    EXPECT_EQ(hand->getCards().size(), handBefore); // drew that many, discarded that many
    EXPECT_EQ(grave->getCards().size(), graveBefore + handBefore);
}

// --- Returned: the card a Return cost returned -----------------------------------------------------

TEST(T8461Support, ReturnedReadsTheCardAReturnCostReturned)
{
    const auto reasons = [](const char *text) {
        const rules::CardFace face = rules::CardScript::parse(QString::fromUtf8(text)).faces.value(0);
        return rules::checkSupport(face).abilities.value(0).reasons;
    };
    // Wonderscape Sage: the returned land pays for the draw, and the discard is gated on it.
    EXPECT_FALSE(reasons("Name:Test Sage\nManaCost:1 U\nTypes:Creature Wizard\nPT:1/3\n"
                         "A:AB$ Draw | Cost$ T Return<1/Land> | NumCards$ 1 | SubAbility$ DBDiscard\n"
                         "SVar:DBDiscard:DB$ Discard | ConditionDefined$ Returned | ConditionPresent$ "
                         "Land.hasANonBasicLandType | ConditionCompare$ EQ0 | Defined$ You | NumCards$ 1 | "
                         "Mode$ TgtChoose\n")
                         .contains(QStringLiteral("defined:Returned")));
    // A cost that returns nothing: there is no returned card to read.
    EXPECT_TRUE(reasons("Name:Test Sage Two\nManaCost:1 U\nTypes:Creature Wizard\nPT:1/3\n"
                        "A:AB$ Draw | Cost$ T | NumCards$ 1 | SubAbility$ DBDiscard\n"
                        "SVar:DBDiscard:DB$ Discard | ConditionDefined$ Returned | ConditionPresent$ Land | "
                        "Defined$ You | NumCards$ 1 | Mode$ TgtChoose\n")
                    .contains(QStringLiteral("defined:Returned")));
}

} // namespace
