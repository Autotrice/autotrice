/** @file t8_909_library_pick_opponent_chooser_test.cpp
 *  @brief TRAIN-T8-909-CHANGEZONE-LIBRARY-PICK-OPPONENT-CHOOSER: Focused slice tests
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
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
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

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"alpha", "Name:Test Alpha\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"beta", "Name:Test Beta\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"gamma", "Name:Test Gamma\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"delta", "Name:Test Delta\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"gifts", "Name:Test Gifts\nManaCost:3 U\nTypes:Instant\n"
              "A:SP$ ChangeZone | Origin$ Library | Destination$ Library | ChangeType$ Card | ChangeNum$ 4 | "
              "RememberChanged$ True | Reveal$ True | Shuffle$ False | DifferentNames$ True | SubAbility$ DBPick\n"
              "SVar:DBPick:DB$ ChangeZone | ValidTgts$ Opponent | DefinedPlayer$ You | Chooser$ Targeted | "
              "NoLooking$ True | Hidden$ True | Origin$ Library | Destination$ Graveyard | "
              "ChangeType$ Card.IsRemembered | ChangeNum$ 2 | Mandatory$ True | Shuffle$ False | "
              "SubAbility$ DBRest\n"
              "SVar:DBRest:DB$ ChangeZoneAll | Origin$ Library | Destination$ Hand | ChangeType$ Card.IsRemembered | "
              "Shuffle$ True | SubAbility$ DBCleanup\n"
              "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"intuit", "Name:Test Intuit\nManaCost:2 U\nTypes:Instant\n"
               "A:SP$ ChangeZone | Origin$ Library | Destination$ Library | ChangeType$ Card | ChangeNum$ 3 | "
               "Mandatory$ True | RememberChanged$ True | Reveal$ True | Shuffle$ False | SubAbility$ DBPick\n"
               "SVar:DBPick:DB$ ChangeZone | ValidTgts$ Opponent | DefinedPlayer$ You | Chooser$ Targeted | "
               "ChangeType$ Card.IsRemembered | Hidden$ True | Origin$ Library | Destination$ Hand | ChangeNum$ 1 | "
               "Mandatory$ True | Shuffle$ False | NoLooking$ True | SubAbility$ DBRest\n"
               "SVar:DBRest:DB$ ChangeZoneAll | Origin$ Library | Destination$ Graveyard | "
               "ChangeType$ Card.IsRemembered | Shuffle$ True | SubAbility$ DBCleanup\n"
               "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Gifts", "Test Intuit", "Test Alpha", "Test Beta", "Test Gamma", "Test Delta"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8909LibraryPickOpponentChooserTest : public ::testing::Test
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
        return player->cmdResolveCard(cmd, rc, ges);
    }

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

    static QList<int> ids(Server_CardZone *z)
    {
        QList<int> out;
        for (const Server_Card *card : z->getCards()) {
            out.append(card->getId());
        }
        return out;
    }

    /// Casts @p name at player 1: the caster searches for the cards called @p found, and the opponent answers the pick
    /// with the cards called @p chosen (names, each once among the found cards).
    void castAndPick(const QString &name, const QStringList &found, const QStringList &chosen)
    {
        Server_Player *caster = players[0];
        Server_Card *spell = put(caster, name, ZoneNames::STACK);
        Command_CreateArrow arrow;
        arrow.set_start_player_id(caster->getPlayerId());
        arrow.set_start_zone(ZoneNames::STACK);
        arrow.set_start_card_id(spell->getId());
        arrow.set_target_player_id(players[1]->getPlayerId());
        ResponseContainer rc(0);
        GameEventStorage arrowEvents;
        ASSERT_EQ(caster->cmdCreateArrow(arrow, rc, arrowEvents), Response::RespOk);
        GameEventStorage ges;
        ASSERT_EQ(resolve(caster, spell, ges), Response::RespOk);
        Event_PromptRequest request = requestOf(ges);
        ASSERT_TRUE(request.has_prompt());
        EXPECT_EQ(request.prompt().responder_player_id(), caster->getPlayerId()) << "the caster searches";
        Command_PromptResponse search;
        search.set_prompt_id(request.prompt().prompt_id());
        for (const QString &want : found) {
            for (int i = 0; i < request.prompt().options_size(); ++i) {
                if (QString::fromStdString(request.prompt().options(i).label()) == want) {
                    search.add_option(i);
                    break;
                }
            }
        }
        ASSERT_EQ(search.option_size(), found.size());
        GameEventStorage next;
        ASSERT_EQ(caster->cmdPromptResponse(search, rc, next), Response::RespOk);
        request = requestOf(next);
        ASSERT_TRUE(request.has_prompt());
        EXPECT_EQ(request.prompt().responder_player_id(), players[1]->getPlayerId()) << "the opponent chooses";
        QStringList offered;
        Command_PromptResponse pick;
        pick.set_prompt_id(request.prompt().prompt_id());
        for (int i = 0; i < request.prompt().options_size(); ++i) {
            const QString label = QString::fromStdString(request.prompt().options(i).label());
            offered.append(label);
            if (chosen.contains(label)) {
                pick.add_option(i);
            }
        }
        QStringList sortedOffered = offered, sortedFound = found;
        sortedOffered.sort();
        sortedFound.sort();
        EXPECT_EQ(sortedOffered, sortedFound) << "only the remembered cards are offered";
        ASSERT_EQ(pick.option_size(), chosen.size());
        GameEventStorage done;
        EXPECT_NE(caster->cmdPromptResponse(pick, rc, done), Response::RespOk) << "only the chooser may answer";
        EXPECT_EQ(players[1]->cmdPromptResponse(pick, rc, done), Response::RespOk);
    }

    static QStringList names(Server_CardZone *z)
    {
        QStringList out;
        for (const Server_Card *card : z->getCards()) {
            out.append(card->getName());
        }
        out.sort();
        return out;
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

TEST_F(T8909LibraryPickOpponentChooserTest, GiftsAndIntuitionAreSupported)
{
    for (const char *name : {"Test Gifts", "Test Intuit"}) {
        const auto lookup = server.library.find(QString::fromLatin1(name));
        ASSERT_TRUE(lookup);
        const auto support = rules::checkSupport(lookup.script->faces[lookup.face]);
        EXPECT_FALSE(support.abilities.isEmpty());
        for (const rules::AbilitySupport &ability : support.abilities) {
            EXPECT_TRUE(ability.supported) << "reasons=" << name << " " << ability.reasons.join(',').toStdString();
        }
    }
}

// Intuition: the opponent takes one of the three found cards for the caster's hand, the rest go to the graveyard.
TEST_F(T8909LibraryPickOpponentChooserTest, OpponentChoosesTheCardForTheHandAndUndoRestores)
{
    startGame();
    Server_Player *caster = players[0];
    Server_CardZone *deck = zone(caster, ZoneNames::DECK);
    Server_CardZone *hand = zone(caster, ZoneNames::HAND);
    Server_CardZone *grave = zone(caster, ZoneNames::GRAVE);
    put(caster, QStringLiteral("Test Intuit"), ZoneNames::HAND);
    const QStringList deckBefore = names(deck), handBefore = names(hand), graveBefore = names(grave);
    castAndPick(QStringLiteral("Test Intuit"), {"Test Alpha", "Test Beta", "Test Gamma"}, {"Test Beta"});
    EXPECT_EQ(deck->getCards().size(), deckBefore.size() - 3);
    QStringList handExpected = handBefore;
    handExpected.removeOne(QStringLiteral("Test Intuit"));
    handExpected.append(QStringLiteral("Test Beta"));
    handExpected.sort();
    EXPECT_EQ(names(hand), handExpected) << "the opponent's pick went to the hand";
    QStringList graveExpected = graveBefore;
    graveExpected << "Test Alpha" << "Test Gamma" << "Test Intuit";
    graveExpected.sort();
    EXPECT_EQ(names(grave), graveExpected) << "the other found cards went to the graveyard";

    GameEventStorage ges;
    ASSERT_EQ(undoResolve(caster, ges), Response::RespOk);
    EXPECT_EQ(names(deck), deckBefore);
    EXPECT_EQ(names(grave), graveBefore);
}

// Gifts Ungiven: the opponent chooses two of four for the graveyard; the rest go to the hand.
TEST_F(T8909LibraryPickOpponentChooserTest, OpponentChoosesTwoForTheGraveyardAndTheRestGoToHand)
{
    startGame();
    Server_Player *caster = players[0];
    Server_CardZone *deck = zone(caster, ZoneNames::DECK);
    Server_CardZone *hand = zone(caster, ZoneNames::HAND);
    Server_CardZone *grave = zone(caster, ZoneNames::GRAVE);
    put(caster, QStringLiteral("Test Gifts"), ZoneNames::HAND);
    const QStringList deckBefore = names(deck), handBefore = names(hand), graveBefore = names(grave);
    castAndPick(QStringLiteral("Test Gifts"), {"Test Alpha", "Test Beta", "Test Gamma", "Test Delta"},
                {"Test Alpha", "Test Delta"});
    EXPECT_EQ(deck->getCards().size(), deckBefore.size() - 4);
    QStringList handExpected = handBefore;
    handExpected.removeOne(QStringLiteral("Test Gifts"));
    handExpected << "Test Beta" << "Test Gamma";
    handExpected.sort();
    EXPECT_EQ(names(hand), handExpected);
    QStringList graveExpected = graveBefore;
    graveExpected << "Test Alpha" << "Test Delta" << "Test Gifts";
    graveExpected.sort();
    EXPECT_EQ(names(grave), graveExpected);

    GameEventStorage ges;
    ASSERT_EQ(undoResolve(caster, ges), Response::RespOk);
    EXPECT_EQ(names(deck), deckBefore);
    QStringList handAfterUndo = handBefore;
    handAfterUndo.removeOne(QStringLiteral("Test Gifts")); // the spell goes back to the stack, not the hand
    EXPECT_EQ(names(hand), handAfterUndo);
    EXPECT_EQ(names(grave), graveBefore);
}

} // namespace
