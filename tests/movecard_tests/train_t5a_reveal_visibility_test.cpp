/** @file train_t5a_reveal_visibility_test.cpp
 *  @brief t5a-reveal-visibility: Hidden / Reveal / NoReveal / AlreadyRevealed / NoLooking on ChangeZone(All) and Dig.
 *         The parameters say who is shown the moved cards, never which cards move; a shape is supported when the
 *         server can honour the value, and the move itself still runs. Uses made-up scripts only.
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
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/zone_move_spec.h>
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
    {"bounce", "Name:Test Hidden Bounce\nManaCost:U\nTypes:Instant\nA:SP$ ChangeZone | ValidTgts$ Creature | Origin$ "
               "Battlefield | Destination$ Hand | Hidden$ True\n"},
    {"seize", "Name:Test Seize\nManaCost:B\nTypes:Sorcery\nA:SP$ ChangeZone | ValidTgts$ Opponent | Origin$ Hand | "
              "Destination$ Exile | DefinedPlayer$ Targeted | Chooser$ You | ChangeType$ Card | Mandatory$ True | "
              "AlreadyRevealed$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 8; ++i) {
        deck.addCard("Test Hidden Bounce", "main");
        deck.addCard("Test Seize", "main");
    }
    for (int i = 0; i < 24; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TrainT5aRevealVisibilityTest : public ::testing::Test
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

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library to @p to (the stack by default).
    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::STACK)
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        Server_CardZone *target = zone(player, to);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, target, 0, 0), Response::RespOk);
                return target->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static void pointAt(Server_Player *from, Server_Card *spell, Server_Player *to, Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(from->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(to->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(from->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
    }

    static void pointAtPlayer(Server_Player *from, Server_Card *spell, Server_Player *to)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(from->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(to->getPlayerId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(from->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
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

    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }
};

QString noticeText(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext)) {
            return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
        }
    }
    return {};
}

// The support side reads every visibility parameter in the forms the resolver can honour, for the shapes that
// carry them in the Forge scripts: a private move of a known card, an already-revealed pick, a search that keeps
// what it finds private without looking again.
TEST(T5RevealVisibilitySupport, ChangeZoneReadsVisibilityParams)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    const auto reasons = [](const char *text) {
        return checkAbilityLink(ScriptAbility::parse(QString::fromLatin1(text)));
    };
    // A permanent's own move back to hand (Corpses of the Lost, Diabolic Servitude).
    EXPECT_EQ(reasons("SP$ ChangeZone | Defined$ Self | Origin$ Battlefield | Destination$ Hand | Hidden$ True"),
              QStringList{});
    // A pick that must be private still refuses Hidden$ False (it would name the card to the table).
    EXPECT_TRUE(reasons("SP$ ChangeZone | ValidTgts$ Opponent | Origin$ Hand | Destination$ Exile | ChangeType$ Card | "
                        "Hidden$ False")
                    .contains(QStringLiteral("param:ChangeZone.Hidden")));
    // A remembered move to the battlefield is private too (Kimoyo Beads: exile, then return them).
    {
        const QString text =
            QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\n"
                           "A:SP$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Exile | "
                           "RememberTargets$ True | SubAbility$ DBR\n"
                           "SVar:DBR:DB$ ChangeZone | Defined$ Remembered | Origin$ All | Destination$ Battlefield | "
                           "Hidden$ True\n");
        const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
        ASSERT_EQ(s.abilities.size(), 1);
        EXPECT_TRUE(s.abilities[0].supported) << s.abilities[0].reasons.join(",").toStdString();
    }
    // A search that reveals its finds is read, with or without the "do not look again" flag.
    EXPECT_EQ(reasons("SP$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Creature | Reveal$ True | "
                      "NoLooking$ True"),
              QStringList{});
    // The search's resolver reads only Reveal$ True / False; All would be silently dropped.
    EXPECT_TRUE(reasons("SP$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Creature | Reveal$ All")
                    .contains(QStringLiteral("param:ChangeZone.Reveal")));
    EXPECT_TRUE(reasons("SP$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Creature | Reveal$ Maybe")
                    .contains(QStringLiteral("param:ChangeZone.Reveal")));
    // A search picks privately: Hidden$ True restates it, Hidden$ False would name the found card to the table.
    EXPECT_EQ(reasons("SP$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Creature | Hidden$ True"),
              QStringList{});
    EXPECT_TRUE(reasons("SP$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Creature | Hidden$ False")
                    .contains(QStringLiteral("param:ChangeZone.Hidden")));
    // NoReveal$ keeps the finds private; it can't say so beside Reveal$ True.
    EXPECT_EQ(reasons("SP$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Creature | NoReveal$ True"),
              QStringList{});
    EXPECT_TRUE(reasons("SP$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Creature | NoReveal$ True "
                        "| Reveal$ True")
                    .contains(QStringLiteral("param:ChangeZone.NoReveal")));
    // The already-revealed pick from a hand (Appetite for Brains and friends).
    EXPECT_EQ(reasons("SP$ ChangeZone | ValidTgts$ Opponent | Origin$ Hand | Destination$ Exile | DefinedPlayer$ "
                      "Targeted | Chooser$ You | ChangeType$ Card | Mandatory$ True | AlreadyRevealed$ True"),
              QStringList{});
    EXPECT_TRUE(reasons("SP$ ChangeZone | ValidTgts$ Opponent | Origin$ Hand | Destination$ Exile | DefinedPlayer$ "
                        "Targeted | Chooser$ You | ChangeType$ Card | Mandatory$ True | AlreadyRevealed$ False")
                    .contains(QStringLiteral("param:ChangeZone.AlreadyRevealed")));
}

TEST(T5RevealVisibilitySupport, ChangeZoneAllReadsHidden)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("AB$ ChangeZoneAll | Cost$ 5 | Origin$ Exile | Destination$ Hand | "
                                                    "ChangeType$ Card.ExiledWithSource | Hidden$ True")),
              QStringList{});
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("AB$ ChangeZoneAll | Cost$ 5 | Origin$ Exile | Destination$ Hand "
                                                      "| ChangeType$ Card.ExiledWithSource | Hidden$ False"))
                    .contains(QStringLiteral("param:ChangeZoneAll.Hidden")));
}

TEST(T5RevealVisibilitySupport, DigReadsNoLookingAndRevealOptional)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ Dig | DigNum$ 1 | ChangeNum$ 1 | NoReveal$ True | NoLooking$ "
                                                    "True | DestinationZone$ Library | LibraryPosition$ 0")),
              QStringList{});
    EXPECT_TRUE(
        checkAbilityLink(ScriptAbility::parse("SP$ Dig | DigNum$ 1 | ChangeNum$ 1 | NoReveal$ True | NoLooking$ "
                                              "False | DestinationZone$ Library | LibraryPosition$ 0"))
            .contains(QStringLiteral("param:Dig.NoLooking")));
    EXPECT_EQ(
        checkAbilityLink(ScriptAbility::parse("SP$ Dig | DigNum$ 1 | ChangeNum$ All | RevealOptional$ True | "
                                              "ChangeValid$ Creature | DestinationZone$ Battlefield | Tapped$ True "
                                              "| DestinationZone2$ Library | LibraryPosition2$ 0")),
        QStringList{});
    EXPECT_TRUE(
        checkAbilityLink(ScriptAbility::parse("SP$ Dig | DigNum$ 1 | ChangeNum$ All | RevealOptional$ False | "
                                              "ChangeValid$ Creature | DestinationZone$ Battlefield | Tapped$ True "
                                              "| DestinationZone2$ Library | LibraryPosition2$ 0"))
            .contains(QStringLiteral("param:Dig.RevealOptional")));
}

// The move spec is the resolve side's reader of the same parameters: a visibility parameter never keeps a move
// from resolving.
TEST(T5RevealVisibilitySupport, ZoneMoveSpecDoesNotRefuseVisibilityParams)
{
    const rules::ZoneMoveSpec spec = rules::ZoneMoveSpec::parse(rules::ScriptAbility::parse(
        "DB$ ChangeZone | Origin$ Graveyard | Destination$ Hand | ChangeType$ Card | Reveal$ True | NoLooking$ True | "
        "AlreadyRevealed$ True"));
    EXPECT_TRUE(spec.unsupported.isEmpty()) << spec.unsupported.join(", ").toStdString();
}

// A targeted bounce that says Hidden$ True resolves: the flagged parameter changes nothing about the move.
TEST_F(TrainT5aRevealVisibilityTest, HiddenTargetedBounceReturnsTheCreatureToHand)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    Server_Card *spell = put(players[0], "Test Hidden Bounce");
    ASSERT_NE(spell, nullptr);
    pointAt(players[0], spell, players[0], bear);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().count(bear), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().count(bear), 0);
    // One automated action, one undo: the creature is back on the battlefield.
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().count(bear), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().count(bear), 0);
}

// An already-revealed pick from an opponent's hand resolves: the caster picks a card and it is exiled.
TEST_F(TrainT5aRevealVisibilityTest, AlreadyRevealedHandPickExilesTheChosenCard)
{
    startGame();
    // The opponent has cards in hand to pick from (the game does not draw for them here); two so the pick is asked.
    Server_CardZone *theirDeck = zone(players[1], ZoneNames::DECK);
    Server_CardZone *theirHand = zone(players[1], ZoneNames::HAND);
    for (int i = 0; i < 2; ++i) {
        CardToMove toHand;
        toHand.set_card_id(0); // the library addresses cards by position
        GameEventStorage deal;
        ASSERT_EQ(players[1]->moveCard(deal, theirDeck, {&toHand}, theirHand, 0, 0), Response::RespOk);
    }
    Server_Card *spell = put(players[0], "Test Seize");
    ASSERT_NE(spell, nullptr);
    pointAtPlayer(players[0], spell, players[1]);
    const int handBefore = theirHand->getCards().size();
    ASSERT_GT(handBefore, 0);
    GameEventStorage first;
    ASSERT_EQ(resolve(players[0], spell, first), Response::RespOk) << noticeText(first).toStdString();
    ASSERT_NE(pendingId(), 0u);
    ASSERT_EQ(game->getPendingResolve()->responderId, players[0]->getPlayerId());
    GameEventStorage second;
    ASSERT_EQ(answer(players[0], pendingId(), {0}, second), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), handBefore - 1);
    EXPECT_EQ(zone(players[1], ZoneNames::EXILE)->getCards().size(), 1);
}

} // namespace
