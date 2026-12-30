/** @file zone_all_shuffle_test.cpp
 *  @brief ChangeZoneAll into libraries with Shuffle$ True: the support check, who shuffles, the following links and
 *         undo. Scripts are made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/event_shuffle.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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
    {"renew", "Name:Test Renew\nManaCost:1 G\nTypes:Sorcery\nA:SP$ ChangeZoneAll | ChangeType$ Card.YouOwn | Origin$ "
              "Graveyard | Destination$ Library | Shuffle$ True | SubAbility$ DBDraw\nSVar:DBDraw:DB$ Draw\n"},
    {"tide", "Name:Test Tide\nManaCost:3 U\nTypes:Sorcery\nA:SP$ ChangeZoneAll | ChangeType$ Creature | Origin$ "
             "Battlefield | Destination$ Library | Shuffle$ True\n"},
    {"reset", "Name:Test Reset\nManaCost:2 U\nTypes:Sorcery\nA:SP$ ChangeZoneAll | ValidTgts$ Player | ChangeType$ "
              "Card | Origin$ Graveyard | Destination$ Library | Shuffle$ True\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"ench", "Name:Test Enchantment\nManaCost:1 W\nTypes:Enchantment\n"},
    {"pushx", "Name:Test Push X\nManaCost:X U\nTypes:Instant\nSVar:X:Count$xPaid\nA:SP$ ChangeZone | ValidTgts$ "
              "Creature | Origin$ Battlefield | Destination$ Library | LibraryPosition$ X\n"},
    {"finds", "Name:Test Finds\nManaCost:1 G\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Library | Destination$ Hand "
              "| ChangeType$ Creature | ShuffleNonMandatory$ True\n"},
    {"recycle", "Name:Test Recycle\nManaCost:1 B\nTypes:Sorcery\nA:SP$ ChangeZone | ValidTgts$ Card.YouOwn | Origin$ "
                "Graveyard | Destination$ Library | Shuffle$ True | ShuffleNonMandatory$ True\n"},
    {"zap", "Name:Test Zap\nManaCost:R\nTypes:Instant\n"},
    {"reversal", "Name:Test Reversal\nManaCost:1 U\nTypes:Instant\nA:SP$ TargetOnly | ValidTgts$ Card | TgtZone$ Stack "
                 "| SubAbility$ DBReturn\nSVar:DBReturn:DB$ ChangeZone | Defined$ Targeted | "
                 "Origin$ Stack | Destination$ Hand\n"},
    {"reversal2", "Name:Test Reversal Two\nManaCost:1 U\nTypes:Instant\nA:SP$ TargetOnly | ValidTgts$ Card | TgtZone$ "
                  "Stack | SubAbility$ DBReturn\nSVar:DBReturn:DB$ ChangeZone | Defined$ Targeted | "
                  "Origin$ Stack | Destination$ Library | Shuffle$ True\n"},
    {"reversal3",
     "Name:Test Reversal Three\nManaCost:1 U\nTypes:Instant\nA:SP$ TargetOnly | ValidTgts$ Card | TgtZone$ "
     "Stack | SubAbility$ DBReturn\nSVar:DBReturn:DB$ ChangeZone | Defined$ Targeted | "
     "Origin$ Stack | Destination$ Command\n"},
    {"dream", "Name:Test Dream Cache\nManaCost:2 U\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Hand | Destination$ "
              "Library | ChangeNum$ 2 | Mandatory$ True | DestinationAlternative$ Library | "
              "LibraryPositionAlternative$ -1\n"},
    {"guidance", "Name:Test Dina Guidance\nManaCost:1 G\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Library | "
                 "Destination$ Hand | ChangeType$ Creature | DestinationAlternative$ Graveyard\n"},
    {"targetshuffle", "Name:Test Target Shuffle\nManaCost:1 U\nTypes:Instant\nA:SP$ ChangeZone | ValidTgts$ Card | "
                      "TgtZone$ Stack | Origin$ Stack | Destination$ Library | Shuffle$ True\n"},
    {"gather", "Name:Test Gather\nManaCost:2 U\nTypes:Sorcery\nA:SP$ ChangeZoneAll | ChangeType$ Creature | Origin$ "
               "Battlefield | Destination$ Command\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Renew", "Test Tide", "Test Reset", "Test Enchantment", "Test Push X", "Test Finds",
                             "Test Recycle", "Test Zap", "Test Reversal", "Test Reversal Two", "Test Reversal Three",
                             "Test Dream Cache", "Test Dina Guidance", "Test Target Shuffle", "Test Gather"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ZoneAllShuffleTest : public ::testing::Test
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

    void startGame(bool commanderRules = false)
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
                          .commanderRules = commanderRules,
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

    static int count(Server_Player *player, const char *zone)
    {
        return player->getZones().value(zone)->getCards().size();
    }

    static int countNamed(Server_Player *player, const char *zone, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(zone)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        GameEventStorage ges;
        return resolveInto(player, card, ges);
    }

    static Response::ResponseCode resolveInto(Server_Player *player, Server_Card *card, GameEventStorage &ges)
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

    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }

    /// Puts @p name on the stack, pays @p x for it when given and points it at @p target.
    static Server_Card *castAt(Server_Player *caster, const QString &name, Server_Card *target, int x = -1)
    {
        Server_CardZone *stack = caster->getZones().value(ZoneNames::STACK);
        QSet<int> before;
        for (const Server_Card *card : stack->getCards()) {
            before.insert(card->getId());
        }
        if (!put(caster, name, ZoneNames::STACK)) {
            return nullptr;
        }
        Server_Card *spell = nullptr;
        for (Server_Card *card : stack->getCards()) {
            if (!before.contains(card->getId())) {
                spell = card;
            }
        }
        if (!spell) {
            return nullptr;
        }
        if (x >= 0) {
            spell->setXPaid(x);
        }
        Command_CreateArrow arrow;
        arrow.set_start_player_id(caster->getPlayerId());
        arrow.set_start_zone(ZoneNames::STACK);
        arrow.set_start_card_id(spell->getId());
        arrow.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        arrow.set_target_zone(target->getZone()->getName().toStdString());
        arrow.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(caster->cmdCreateArrow(arrow, rc, ges), Response::RespOk);
        return spell;
    }

    static QStringList names(Server_Player *player)
    {
        QStringList out;
        for (const Server_Card *card : player->getZones().value(ZoneNames::DECK)->getCards()) {
            out.append(card->getName());
        }
        return out;
    }
};

TEST_F(ZoneAllShuffleTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    const QString base = "SP$ ChangeZoneAll | ChangeType$ Card.YouOwn | Origin$ Graveyard | Destination$ Library";
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(base + " | Shuffle$ True")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(base)), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(base + " | LibraryPosition$ -1")), QStringList{});
    // Shuffle$ False into a library, a shuffle elsewhere, or a following library-reading link: manual.
    for (const QString &manual :
         {base + " | Shuffle$ False", base + " | Shuffle$ True | SubAbility$ DBMill",
          QString("SP$ ChangeZoneAll | ChangeType$ Card | Origin$ Graveyard | Destination$ Hand | Shuffle$ True")}) {
        EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse(manual)).isEmpty()) << manual.toStdString();
    }
}

TEST_F(ZoneAllShuffleTest, OwnGraveyardGoesIntoTheLibraryThenDrawsAndIsUndone)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    put(players[0], "Test Enchantment", ZoneNames::GRAVE);
    put(players[1], "Test Bear", ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Test Renew", ZoneNames::STACK);
    const int deck = count(players[0], ZoneNames::DECK);
    const int hand = count(players[0], ZoneNames::HAND);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::DECK), deck + 2 - 1);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), hand + 1);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Enchantment"), 0);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE), 1);
    // The drawn card may be one that was just shuffled in: undo puts it back in the library first (#2790).
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::DECK), deck);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), hand);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE), 2);
    EXPECT_EQ(countNamed(players[0], ZoneNames::STACK, "Test Renew"), 1);
}

TEST_F(ZoneAllShuffleTest, CreaturesGoIntoTheirOwnersLibraries)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[2], "Test Bear", ZoneNames::TABLE);
    put(players[2], "Test Enchantment", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Tide", ZoneNames::STACK);
    const int deck1 = count(players[1], ZoneNames::DECK);
    const int deck2 = count(players[2], ZoneNames::DECK);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::DECK), deck1 + 1);
    EXPECT_EQ(count(players[2], ZoneNames::DECK), deck2 + 1);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE), 0);
    EXPECT_EQ(count(players[2], ZoneNames::TABLE), 1);
}

TEST_F(ZoneAllShuffleTest, TargetedPlayersGraveyardOnly)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    put(players[1], "Test Bear", ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Test Reset", ZoneNames::STACK);
    const int deck = count(players[1], ZoneNames::DECK);
    Command_CreateArrow arrow;
    arrow.set_start_player_id(players[0]->getPlayerId());
    arrow.set_start_zone(ZoneNames::STACK);
    arrow.set_start_card_id(spell->getId());
    arrow.set_target_player_id(players[1]->getPlayerId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdCreateArrow(arrow, rc, ges), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::DECK), deck + 1);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE), 0);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Bear"), 1);
}

TEST_F(ZoneAllShuffleTest, LibraryPositionXSupportCheck)
{
    const QString base = QStringLiteral("Name:Test Push\nManaCost:X U\nTypes:Instant\nSVar:X:Count$xPaid\n"
                                        "A:SP$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | "
                                        "Destination$ Library | LibraryPosition$ ");
    const auto supported = [&](const char *position) {
        const rules::FaceSupport support = rules::checkSupport(
            rules::CardScript::parse(base + QString::fromLatin1(position) + QLatin1Char('\n')).faces[0]);
        return support.abilities.size() == 1 && support.abilities[0].supported;
    };
    EXPECT_TRUE(supported("X")) << "an amount the server can work out when the move resolves";
    EXPECT_TRUE(supported("2"));
    EXPECT_FALSE(supported("-2")) << "below the bottom is not a position";
}

TEST_F(ZoneAllShuffleTest, LibraryPositionXIsWorkedOutAtResolveAndUndone)
{
    startGame();
    Server_Card *victim = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(victim, nullptr);
    const QStringList before = names(players[1]);
    Server_Card *spell = castAt(players[0], "Test Push X", victim, 2);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    QStringList expected = before;
    expected.insert(2, QStringLiteral("Test Bear"));
    EXPECT_EQ(names(players[1]), expected) << "X = 2 puts the card third from the top";
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(names(players[1]), before);
    EXPECT_EQ(players[1]->getZones().value(ZoneNames::TABLE)->getCards().size(), 1);
}

Event_PromptRequest requestOf(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext)) {
            return event.GetExtension(Event_PromptRequest::ext);
        }
    }
    return {};
}

int optionWithLabel(const Event_PromptRequest &request, const char *label)
{
    for (int i = 0; i < request.prompt().options_size(); ++i) {
        if (request.prompt().options(i).label() == label) {
            return i;
        }
    }
    return -1;
}

bool hasShuffle(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        if (item->getGameEvent().HasExtension(Event_Shuffle::ext)) {
            return true;
        }
    }
    return false;
}

QString refusalReason(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext)) {
            const Event_GameLogNotice notice = event.GetExtension(Event_GameLogNotice::ext);
            if (notice.notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                return QString::fromStdString(notice.reason());
            }
        }
    }
    return {};
}

TEST_F(ZoneAllShuffleTest, ShuffleNonMandatorySupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(
                  ScriptAbility::parse("SP$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Creature | "
                                       "ShuffleNonMandatory$ True")),
              QStringList{});
    EXPECT_EQ(
        checkAbilityLink(ScriptAbility::parse("SP$ ChangeZone | ValidTgts$ Card.YouOwn | Origin$ Graveyard | "
                                              "Destination$ Library | Shuffle$ True | ShuffleNonMandatory$ True")),
        QStringList{});
    // It makes an existing shuffle optional: with neither a search nor Shuffle$ True there is nothing to make optional.
    EXPECT_FALSE(checkAbilityLink(
                     ScriptAbility::parse(
                         "SP$ ChangeZone | Origin$ Battlefield | Destination$ Graveyard | ShuffleNonMandatory$ True"))
                     .isEmpty());
    EXPECT_FALSE(
        checkAbilityLink(
            ScriptAbility::parse("SP$ ChangeZone | Origin$ Library | Destination$ Hand | ShuffleNonMandatory$ Maybe"))
            .isEmpty());
}

// #2181 made `ShuffleNonMandatory$` on a library search a mark of a conditional shuffle, never a question: the
// search goes straight to the pick and the library is shuffled afterwards.
TEST_F(ZoneAllShuffleTest, SearchAsksNoShuffleQuestionAndShuffles)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Finds", ZoneNames::STACK);
    GameEventStorage ask;
    ASSERT_EQ(resolveInto(players[0], spell, ask), Response::RespOk) << refusalReason(ask).toStdString();
    const Event_PromptRequest question = requestOf(ask);
    EXPECT_EQ(optionWithLabel(question, "Don't shuffle"), -1) << "no shuffle question";
    EXPECT_EQ(optionWithLabel(question, "Shuffle your library"), -1) << "no shuffle question";
    const int bear = optionWithLabel(question, "Test Bear");
    ASSERT_GE(bear, 0) << "the search pick comes first";
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], pendingId(), {unsigned(bear)}, done), Response::RespOk);
    EXPECT_EQ(countNamed(players[0], ZoneNames::HAND, "Test Bear"), 1);
    EXPECT_TRUE(hasShuffle(done)) << "the library was shuffled after the search";
}

// A targeted move into a library with `ShuffleNonMandatory$ True` still asks (see
// TargetedMoveShuffleQuestionCanBeDeclined); accepting shuffles.
TEST_F(ZoneAllShuffleTest, TargetedMoveShuffleQuestionCanBeAccepted)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::GRAVE);
    ASSERT_NE(bear, nullptr);
    const int inLibrary = countNamed(players[0], ZoneNames::DECK, "Test Bear");
    Server_Card *spell = castAt(players[0], "Test Recycle", bear);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ask;
    ASSERT_EQ(resolveInto(players[0], spell, ask), Response::RespOk) << refusalReason(ask).toStdString();
    ASSERT_EQ(optionWithLabel(requestOf(ask), "Shuffle your library"), 0);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], pendingId(), {0u}, done), Response::RespOk);
    EXPECT_EQ(countNamed(players[0], ZoneNames::DECK, "Test Bear"), inLibrary + 1);
    EXPECT_TRUE(hasShuffle(done)) << "the library was shuffled";
}

TEST_F(ZoneAllShuffleTest, StackDefinedSupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(
                  ScriptAbility::parse("DB$ ChangeZone | Defined$ Targeted | Origin$ Stack | Destination$ Hand")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(
                  ScriptAbility::parse("DB$ ChangeZone | Defined$ TriggeredSpellAbility | Origin$ Stack | Destination$ "
                                       "Library | LibraryPosition$ -1 | Shuffle$ True")),
              QStringList{});
    for (const char *manual :
         {"DB$ ChangeZone | Defined$ Targeted | Origin$ Stack | Destination$ Battlefield",
          "DB$ ChangeZone | Defined$ Targeted | Origin$ Stack | Destination$ Library | LibraryPosition$ 2",
          "DB$ ChangeZone | Defined$ Targeted | Origin$ Stack | Destination$ Hand | Shuffle$ True"}) {
        EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse(manual)).isEmpty()) << manual;
    }
}

TEST_F(ZoneAllShuffleTest, TargetedSpellIsReturnedToItsOwnersHand)
{
    startGame();
    Server_Card *zap = put(players[0], "Test Zap", ZoneNames::STACK);
    ASSERT_NE(zap, nullptr);
    Server_Card *reversal = castAt(players[0], "Test Reversal", zap);
    ASSERT_NE(reversal, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolveInto(players[0], reversal, ges), Response::RespOk) << refusalReason(ges).toStdString();
    EXPECT_EQ(countNamed(players[0], ZoneNames::HAND, "Test Zap"), 1);
    EXPECT_EQ(countNamed(players[0], ZoneNames::STACK, "Test Zap"), 0);
}

TEST_F(ZoneAllShuffleTest, TargetedSpellIsShuffledIntoItsOwnersLibrary)
{
    startGame();
    Server_Card *zap = put(players[0], "Test Zap", ZoneNames::STACK);
    ASSERT_NE(zap, nullptr);
    const int inLibrary = countNamed(players[0], ZoneNames::DECK, "Test Zap");
    Server_Card *reversal = castAt(players[0], "Test Reversal Two", zap);
    ASSERT_NE(reversal, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolveInto(players[0], reversal, ges), Response::RespOk) << refusalReason(ges).toStdString();
    EXPECT_EQ(countNamed(players[0], ZoneNames::DECK, "Test Zap"), inLibrary + 1);
    EXPECT_TRUE(hasShuffle(ges));
}

TEST_F(ZoneAllShuffleTest, TargetedSpellIsShuffledIntoItsOwnersLibraryFromTheStack)
{
    startGame();
    Server_Card *zap = put(players[0], "Test Zap", ZoneNames::STACK);
    ASSERT_NE(zap, nullptr);
    const int inLibrary = countNamed(players[0], ZoneNames::DECK, "Test Zap");
    Server_Card *spell = castAt(players[0], "Test Target Shuffle", zap);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolveInto(players[0], spell, ges), Response::RespOk) << refusalReason(ges).toStdString();
    EXPECT_EQ(countNamed(players[0], ZoneNames::DECK, "Test Zap"), inLibrary + 1);
    EXPECT_TRUE(hasShuffle(ges));
}

TEST_F(ZoneAllShuffleTest, TargetedSpellGoesToTheCommandZone)
{
    startGame(true); // the command zone exists only with Commander rules on
    Server_Card *zap = put(players[0], "Test Zap", ZoneNames::STACK);
    ASSERT_NE(zap, nullptr);
    Server_Card *reversal = castAt(players[0], "Test Reversal Three", zap);
    ASSERT_NE(reversal, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolveInto(players[0], reversal, ges), Response::RespOk) << refusalReason(ges).toStdString();
    EXPECT_EQ(countNamed(players[0], ZoneNames::COMMAND, "Test Zap"), 1);
    EXPECT_EQ(countNamed(players[0], ZoneNames::STACK, "Test Zap"), 0);
}

TEST_F(ZoneAllShuffleTest, DestinationAlternativeSupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "SP$ ChangeZone | Origin$ Hand | Destination$ Library | ChangeNum$ 2 | DestinationAlternative$ "
                  "Library | LibraryPositionAlternative$ -1")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(
                  ScriptAbility::parse("SP$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Creature | "
                                       "DestinationAlternative$ Graveyard")),
              QStringList{});
    // A conditional alternative whose expression can't be read without the face's SVars, and a destination the
    // server doesn't read, stay manual.
    for (const char *manual :
         {"SP$ ChangeZone | Origin$ Library | Destination$ Hand | DestinationAlternative$ Battlefield | DestAltSVar$ X",
          "SP$ ChangeZone | Origin$ Hand | Destination$ Library | DestinationAlternative$ Exile"}) {
        EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse(manual)).isEmpty()) << manual;
    }
}

TEST_F(ZoneAllShuffleTest, HandCardsGoToTheBottomByChoice)
{
    startGame();
    for (int i = 0; i < 3; ++i) {
        put(players[0], "Test Bear", ZoneNames::HAND);
    }
    Server_Card *spell = put(players[0], "Test Dream Cache", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ask;
    ASSERT_EQ(resolveInto(players[0], spell, ask), Response::RespOk) << refusalReason(ask).toStdString();
    const Event_PromptRequest pick = requestOf(ask);
    EXPECT_GE(pick.prompt().options_size(), 2) << "text=" << pick.prompt().text();
    const QString first = QString::fromStdString(pick.prompt().options(0).label());
    const QString second = QString::fromStdString(pick.prompt().options(1).label());
    GameEventStorage choose;
    ASSERT_EQ(answer(players[0], pendingId(), {0u, 1u}, choose), Response::RespOk);
    const Event_PromptRequest position = requestOf(choose);
    ASSERT_EQ(optionWithLabel(position, "Bottom of library"), 1);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], pendingId(), {1u}, done), Response::RespOk);
    const QList<Server_Card *> library = players[0]->getZones().value(ZoneNames::DECK)->getCards();
    ASSERT_GE(library.size(), 2);
    EXPECT_EQ(library.at(library.size() - 2)->getName(), first);
    EXPECT_EQ(library.at(library.size() - 1)->getName(), second);
}

TEST_F(ZoneAllShuffleTest, HandCardsGoToTheTopByChoice)
{
    startGame();
    for (int i = 0; i < 3; ++i) {
        put(players[0], "Test Bear", ZoneNames::HAND);
    }
    Server_Card *spell = put(players[0], "Test Dream Cache", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ask;
    ASSERT_EQ(resolveInto(players[0], spell, ask), Response::RespOk) << refusalReason(ask).toStdString();
    const Event_PromptRequest pick = requestOf(ask);
    ASSERT_GE(pick.prompt().options_size(), 2);
    const QString first = QString::fromStdString(pick.prompt().options(0).label());
    const QString second = QString::fromStdString(pick.prompt().options(1).label());
    GameEventStorage choose;
    ASSERT_EQ(answer(players[0], pendingId(), {0u, 1u}, choose), Response::RespOk);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], pendingId(), {0u}, done), Response::RespOk);
    const QList<Server_Card *> library = players[0]->getZones().value(ZoneNames::DECK)->getCards();
    ASSERT_GE(library.size(), 2);
    EXPECT_EQ(library.at(0)->getName(), first);
    EXPECT_EQ(library.at(1)->getName(), second);
}

TEST_F(ZoneAllShuffleTest, SearchCardGoesToTheGraveyardByChoice)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Dina Guidance", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ask;
    ASSERT_EQ(resolveInto(players[0], spell, ask), Response::RespOk) << refusalReason(ask).toStdString();
    const Event_PromptRequest question = requestOf(ask);
    ASSERT_EQ(optionWithLabel(question, "Into your graveyard"), 1);
    GameEventStorage pick;
    ASSERT_EQ(answer(players[0], pendingId(), {1u}, pick), Response::RespOk);
    const int bear = optionWithLabel(requestOf(pick), "Test Bear");
    ASSERT_GE(bear, 0);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], pendingId(), {unsigned(bear)}, done), Response::RespOk);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_EQ(countNamed(players[0], ZoneNames::HAND, "Test Bear"), 0);
}

TEST_F(ZoneAllShuffleTest, TargetedMoveShuffleQuestionCanBeDeclined)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::GRAVE);
    ASSERT_NE(bear, nullptr);
    const int inLibrary = countNamed(players[0], ZoneNames::DECK, "Test Bear");
    Server_Card *spell = castAt(players[0], "Test Recycle", bear);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ask;
    ASSERT_EQ(resolveInto(players[0], spell, ask), Response::RespOk) << refusalReason(ask).toStdString();
    ASSERT_NE(optionWithLabel(requestOf(ask), "Don't shuffle"), -1);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], pendingId(), {1u}, done), Response::RespOk);
    EXPECT_EQ(countNamed(players[0], ZoneNames::DECK, "Test Bear"), inLibrary + 1);
    EXPECT_FALSE(hasShuffle(done));
}

TEST_F(ZoneAllShuffleTest, CreaturesGoIntoTheirOwnersCommandZones)
{
    startGame(true); // the command zone exists only with Commander rules on
    put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[0], "Test Enchantment", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Gather", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolveInto(players[0], spell, ges), Response::RespOk) << refusalReason(ges).toStdString();
    // The mass move goes to each owner's command zone; ChangeType$ Creature leaves the enchantment.
    EXPECT_EQ(countNamed(players[0], ZoneNames::COMMAND, "Test Bear"), 1);
    EXPECT_EQ(countNamed(players[1], ZoneNames::COMMAND, "Test Bear"), 1);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Enchantment"), 1);
}

} // namespace
