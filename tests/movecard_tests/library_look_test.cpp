/** @file library_look_test.cpp
 *  @brief Tests for Scry, Surveil and Dig (PROMPT-S3): the support check, the pick and order prompts, who sees the
 *         cards, stale answers and undo. Scripts are made-up cards.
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

#include <QFile>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_closed.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/event_reveal_cards.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_zone.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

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
    {"scry2", "Name:Test Scry\nManaCost:U\nTypes:Sorcery\nA:SP$ Scry | ScryNum$ 2\n"},
    {"scry3", "Name:Test Scry Three\nManaCost:U\nTypes:Sorcery\nA:SP$ Scry | ScryNum$ 3\n"},
    {"opt", "Name:Test Opt\nManaCost:U\nTypes:Instant\nA:SP$ Scry | ScryNum$ 1 | SubAbility$ DBDraw\nSVar:DBDraw:DB$ "
            "Draw | Defined$ You | NumCards$ 1\n"},
    {"surveil", "Name:Test Surveil\nManaCost:B\nTypes:Sorcery\nA:SP$ Surveil | Amount$ 2\n"},
    {"surveilx", "Name:Test Surveil X\nManaCost:B\nTypes:Sorcery\nA:SP$ Surveil | Amount$ X\nSVar:X:Number$3\n"},
    {"surveilzero",
     "Name:Test Surveil Zero\nManaCost:B\nTypes:Sorcery\nA:SP$ Surveil | Amount$ X\nSVar:X:Number$2/Minus.2\n"},
    {"sleight",
     "Name:Test Sleight\nManaCost:U\nTypes:Sorcery\nA:SP$ Dig | DigNum$ 3 | ChangeNum$ 1 | NoReveal$ True\n"},
    {"digexile", "Name:Test Dig Exile\nManaCost:R\nTypes:Sorcery\nA:SP$ Dig | DigNum$ 3 | ChangeNum$ All | "
                 "DestinationZone$ Exile | RememberChanged$ True | SubAbility$ DBBack\n"
                 "SVar:DBBack:DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ Hand | SubAbility$ "
                 "DBCleanup\nSVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"digimprint", "Name:Test Dig Imprint\nManaCost:R\nTypes:Sorcery\nA:SP$ Dig | DigNum$ 3 | ChangeNum$ All | "
                   "DestinationZone$ Exile | Imprint$ True\n"},
    {"digfield",
     "Name:Test Dig Field\nManaCost:G\nTypes:Sorcery\nA:SP$ Dig | DigNum$ 3 | ChangeNum$ 1 | DestinationZone$ "
     "Battlefield | DestinationZone2$ Graveyard | Reveal$ True\nSVar:X:Count$ValidHand Card.YouCtrl\n"},
    {"digx", "Name:Test Dig X\nManaCost:G\nTypes:Sorcery\nA:SP$ Dig | DigNum$ X | ChangeNum$ 1 | NoReveal$ "
             "True\nSVar:X:Number$3/Plus.1\n"},
    // DIG-PARAMS: Gonti-shaped (target opponent, exile one face down) and Tapped onto the
    // battlefield.
    {"gonti", "Name:Test Gonti Dig\nManaCost:2 B\nTypes:Sorcery\nA:SP$ Dig | ValidTgts$ Opponent | DigNum$ 4 | "
              "ChangeNum$ 1 | DestinationZone$ Exile | "
              "ExileFaceDown$ True | NoReveal$ True | RestRandomOrder$ True\n"},
    {"maylook", "Name:Test Dig May Look\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Dig | DigNum$ 2 | ChangeNum$ All | "
                "DestinationZone$ Exile | ExileFaceDown$ True | WithMayLook$ True\n"},
    {"maylooktgt", "Name:Test Dig May Look Target\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Dig | ValidTgts$ Opponent | "
                   "DigNum$ 2 | ChangeNum$ All | DestinationZone$ Exile | ExileFaceDown$ True | WithMayLook$ "
                   "True\n"},
    {"forcereveal", "Name:Test Dig Force Reveal\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Dig | ValidTgts$ Opponent | "
                    "DigNum$ 2 | ChangeNum$ 1 | Choser$ Targeted | DestinationZone$ Hand | DestinationZone2$ "
                    "Graveyard | NoReveal$ True | ForceRevealToController$ True\n"},
    {"digopp", "Name:Test Dig Opponent\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Dig | DigNum$ 3 | ChangeNum$ 1 | "
               "Choser$ Opponent | DestinationZone$ Exile | DestinationZone2$ Library | LibraryPosition2$ -1 | "
               "SkipReorder$ True | NoReveal$ True\n"},
    {"digtapped", "Name:Test Dig Tapped\nManaCost:G\nTypes:Sorcery\nA:SP$ Dig | DigNum$ 3 | ChangeNum$ 1 | "
                  "DestinationZone$ Battlefield | "
                  "Tapped$ True | DestinationZone2$ Graveyard\n"},
    {"digtargeted", "Name:Test Dig Targeted\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Dig | ValidTgts$ Opponent | "
                    "DigNum$ 3 | ChangeNum$ 1 | Choser$ Targeted | DestinationZone$ Hand | "
                    "DestinationZone2$ Graveyard | NoReveal$ True\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"walker", "Name:Test Walker\nManaCost:3 U\nTypes:Legendary Planeswalker Jace\nLoyalty:4\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Scry", "Test Scry Three", "Test Opt", "Test Surveil", "Test Surveil X", "Test Surveil Zero",
          "Test Sleight", "Test Dig Exile", "Test Dig Imprint", "Test Dig Field", "Test Dig X", "Test Gonti Dig",
          "Test Dig Tapped", "Test Dig May Look", "Test Dig May Look Target", "Test Dig Force Reveal",
          "Test Dig Targeted", "Test Dig Opponent"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Test Bear", "main");
    }
    deck.addCard("Test Walker", "main");
    return deck.writeToString_Native().toStdString();
}

QList<Event_GameLogNotice> noticesOf(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
{
    QList<Event_GameLogNotice> result;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() == type) {
            result.append(event.GetExtension(Event_GameLogNotice::ext));
        }
    }
    return result;
}

/// The private reveals sent to @p recipient (ForceRevealToController$ / WithMayLook$).
QList<Event_RevealCards> privateRevealsOf(const GameEventStorage &ges, int recipient)
{
    QList<Event_RevealCards> result;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_RevealCards::ext) &&
            item->getRecipients().testFlag(GameEventStorageItem::SendToPrivate) &&
            item->getPrivatePlayerId() == recipient) {
            result.append(event.GetExtension(Event_RevealCards::ext));
        }
    }
    return result;
}

Event_PromptRequest requestOf(const GameEventStorage &ges, bool toOthers = false)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext) &&
            item->getRecipients().testFlag(GameEventStorageItem::SendToOthers) == toOthers) {
            return event.GetExtension(Event_PromptRequest::ext);
        }
    }
    return {};
}

class LibraryLookTest : public ::testing::Test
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
        rng = &testRng; // the grouped test's RNG_Abstract *rng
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

    /// Moves the first card called @p name from the library to the stack, so only bears are left near the top.
    static Server_Card *cast(Server_Player *player, const QString &name)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *stack = player->getZones().value(ZoneNames::STACK);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, stack, 0, 0), Response::RespOk);
                return stack->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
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

    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }
};

TEST_F(LibraryLookTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ Scry | ScryNum$ 2")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ Scry | ScryNum$ 1 | Defined$ You")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ Surveil | Amount$ 3")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ Dig | DigNum$ 3 | ChangeNum$ 1 | NoReveal$ True")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "SP$ Dig | DigNum$ 5 | ChangeNum$ 1 | Optional$ True | NoReveal$ True | DestinationZone$ Graveyard")),
              QStringList{});
    // What stays manual, and why.
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ Scry | ScryNum$ X")),
              QStringList{QStringLiteral("expr:Scry.ScryNum")});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ Scry | ScryNum$ 21")),
              QStringList{QStringLiteral("cap:Scry.ScryNum")});
    EXPECT_EQ(checkAbilityLink(
                  ScriptAbility::parse("SP$ Dig | DigNum$ 5 | ChangeNum$ 1 | NoReveal$ True | ChangeValid$ Creature")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ Dig | DigNum$ 3 | ChangeNum$ 1")),
              QStringList{}); // public pick
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("SP$ Dig | DigNum$ 3 | NoReveal$ True | DestinationZone$ Ante"))
                    .contains(QStringLiteral("dig:destination")));
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "SP$ Dig | DigNum$ 3 | ChangeNum$ All | DestinationZone$ Exile | RememberChanged$ True")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "SP$ Dig | DigNum$ 4 | ChangeNum$ 1 | Reveal$ True | Optional$ True | DestinationZone$ Battlefield | "
                  "DestinationZone2$ Library | LibraryPosition$ 0 | LibraryPosition2$ -1 | RestRandomOrder$ True")),
              QStringList{});
    {
        const QMap<QString, QString> svars{{"X", "Count$ValidHand Card.YouCtrl"}};
        EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ Dig | DigNum$ 3 | ChangeNum$ X"), false, &svars),
                  QStringList{});
        EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("SP$ Dig | DigNum$ 3 | ChangeNum$ X"))
                        .contains(QStringLiteral("expr:Dig.ChangeNum")));
    }
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("SP$ Dig | DigNum$ 3 | DestinationZone2$ Battlefield"))
                    .contains(QStringLiteral("dig:destination2")));
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("SP$ Dig | DigNum$ 3 | LibraryPosition$ 99"))
                    .contains(QStringLiteral("dig:library-position")));
    // DIG-PARAMS: face down only into exile, Tapped only onto the battlefield, player targets
    // only.
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("SP$ Dig | DigNum$ 3 | ExileFaceDown$ True"))
                    .contains(QStringLiteral("param:Dig.ExileFaceDown")));
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "SP$ Dig | DigNum$ 3 | ChangeNum$ 1 | DestinationZone$ Exile | ExileFaceDown$ True | "
                  "NoReveal$ True | ValidTgts$ Opponent")),
              QStringList{});
    // DIG-WITHMAYLOOK: the look permission is per card and player, so another player's library (a targeted or
    // Defined$ dig) is fine too.
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ Dig | DigNum$ 3 | DestinationZone$ Exile | "
                                                    "ExileFaceDown$ True | WithMayLook$ True")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ Dig | DigNum$ 3 | DestinationZone$ Exile | "
                                                    "ExileFaceDown$ True | Defined$ Opponent | WithMayLook$ True")),
              QStringList{});
    EXPECT_EQ(
        checkAbilityLink(ScriptAbility::parse("SP$ Dig | DigNum$ 3 | ChangeNum$ 1 | ValidTgts$ Opponent | "
                                              "DestinationZone$ Exile | ExileFaceDown$ True | WithMayLook$ True")),
        QStringList{});
    for (const char *bad : {"SP$ Dig | DigNum$ 3 | DestinationZone$ Exile | WithMayLook$ True",
                            "SP$ Dig | DigNum$ 3 | DestinationZone$ Exile | ExileFaceDown$ True | WithMayLook$ False",
                            "SP$ Dig | DigNum$ 3 | DestinationZone$ Hand | ExileFaceDown$ True | WithMayLook$ True"}) {
        EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse(QString::fromLatin1(bad)))
                        .contains(QStringLiteral("param:Dig.WithMayLook")))
            << bad;
    }
    // ForceRevealToController$ / ForceRevealToChoser$ show the looked cards to that player privately.
    EXPECT_EQ(
        checkAbilityLink(ScriptAbility::parse("SP$ Dig | DigNum$ 3 | ChangeNum$ 1 | ForceRevealToController$ True")),
        QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ Dig | DigNum$ 3 | ChangeNum$ 1 | ForceRevealToChoser$ True")),
              QStringList{});
    EXPECT_TRUE(
        checkAbilityLink(ScriptAbility::parse("SP$ Dig | DigNum$ 3 | ChangeNum$ 1 | ForceRevealToController$ False"))
            .contains(QStringLiteral("param:Dig.ForceRevealToController")));
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("SP$ Dig | DigNum$ 3 | ChangeNum$ 1 | ValidTgts$ Opponent"))
                    .contains(QStringLiteral("dig:targeted-destination")));
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "SP$ Dig | DigNum$ 3 | ChangeNum$ 1 | DestinationZone$ Battlefield | Tapped$ True")),
              QStringList{});
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("SP$ Dig | DigNum$ 3 | ChangeNum$ 1 | Tapped$ True"))
                    .contains(QStringLiteral("param:Dig.Tapped")));
    EXPECT_FALSE(
        checkAbilityLink(ScriptAbility::parse("SP$ Dig | DigNum$ 3 | ValidTgts$ Creature | DestinationZone$ Exile"))
            .isEmpty());
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ Dig | DigNum$ 3 | ChangeNum$ All | NoReveal$ True")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ Dig | DigNum$ 3 | ChangeNum$ Any | NoReveal$ True")),
              QStringList{});
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("SP$ Dig | DigNum$ 3 | ChangeNum$ Some | NoReveal$ True"))
                    .contains(QStringLiteral("expr:Dig.ChangeNum")));
    EXPECT_NE(EffectHandlerRegistry::instance().find(QStringLiteral("Scry")), nullptr);
    EXPECT_NE(EffectHandlerRegistry::instance().find(QStringLiteral("Surveil")), nullptr);
    EXPECT_NE(EffectHandlerRegistry::instance().find(QStringLiteral("Dig")), nullptr);
}

TEST_F(LibraryLookTest, ScryPutsPickedCardsOnTheBottomAndUndoes)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Scry");
    const QList<int> before = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest full = requestOf(ges);
    EXPECT_EQ(full.prompt().kind(), ServerInfo_Prompt::PICK_CARDS);
    EXPECT_EQ(full.prompt().min(), 0u);
    EXPECT_EQ(full.prompt().max(), 2u);
    ASSERT_EQ(full.prompt().options_size(), 2);
    // The looking player gets the cards; everyone else only that a look is going on.
    EXPECT_EQ(full.prompt().options(0).card().id(), before[0]);
    EXPECT_EQ(full.prompt().options(1).card().id(), before[1]);
    EXPECT_EQ(requestOf(ges, true).prompt().options_size(), 0);
    EXPECT_EQ(library(players[0]), before); // nothing moves until answered

    GameEventStorage done;
    ASSERT_EQ(answer(players[0], full.prompt().prompt_id(), {0}, done), Response::RespOk);
    EXPECT_EQ(pendingId(), 0u); // one card left, so no order question
    QList<int> expected = before.mid(1);
    expected.append(before[0]);
    EXPECT_EQ(library(players[0]), expected);
    const auto notices = noticesOf(done, Event_GameLogNotice::LIBRARY_LOOKED);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_EQ(notices[0].value(), 2);
    EXPECT_EQ(notices[0].reason().find("1 to the bottom") != std::string::npos, true);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(library(players[0]), before);
}

TEST_F(LibraryLookTest, ScryOrdersTheCardsLeftOnTop)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Scry Three");
    const QList<int> before = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const unsigned pick = requestOf(ges).prompt().prompt_id();
    GameEventStorage second;
    ASSERT_EQ(answer(players[0], pick, {}, second), Response::RespOk); // none to the bottom
    const Event_PromptRequest order = requestOf(second);
    EXPECT_EQ(order.prompt().kind(), ServerInfo_Prompt::ORDER_CARDS);
    ASSERT_EQ(order.prompt().options_size(), 3);
    EXPECT_EQ(order.prompt().min(), 3u);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], order.prompt().prompt_id(), {2, 0, 1}, done), Response::RespOk);
    EXPECT_EQ(library(players[0]).mid(0, 3), (QList<int>{before[2], before[0], before[1]}));
    EXPECT_EQ(library(players[0]).mid(3), before.mid(3));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(library(players[0]), before);
}

TEST_F(LibraryLookTest, SurveilSendsPickedCardsToTheGraveyard)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Surveil");
    const QList<int> before = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], requestOf(ges).prompt().prompt_id(), {1}, done), Response::RespOk);
    EXPECT_EQ(library(players[0]), (QList<int>{before[0]}) + before.mid(2));
    EXPECT_NE(players[0]->getZones().value(ZoneNames::GRAVE)->getCard(before[1]), nullptr);

    // A card that left the graveyard by hand makes undo refuse and change nothing.
    Server_CardZone *grave = players[0]->getZones().value(ZoneNames::GRAVE);
    Server_CardZone *hand = players[0]->getZones().value(ZoneNames::HAND);
    CardToMove move;
    move.set_card_id(before[1]);
    GameEventStorage manual;
    ASSERT_EQ(players[0]->moveCard(manual, grave, {&move}, hand, 0, 0), Response::RespOk);
    EXPECT_EQ(undoResolve(players[0]), Response::RespContextError);
    EXPECT_EQ(library(players[0]), (QList<int>{before[0]}) + before.mid(2));
}

TEST_F(LibraryLookTest, DigTakesOneToHandAndOrdersTheRestOnTheBottom)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Sleight");
    const QList<int> before = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest pick = requestOf(ges);
    EXPECT_EQ(pick.prompt().min(), 1u);
    EXPECT_EQ(pick.prompt().max(), 1u);
    EXPECT_EQ(pick.prompt().options_size(), 3);
    GameEventStorage second;
    ASSERT_EQ(answer(players[0], pick.prompt().prompt_id(), {2}, second), Response::RespOk);
    const Event_PromptRequest order = requestOf(second);
    EXPECT_EQ(order.prompt().kind(), ServerInfo_Prompt::ORDER_CARDS);
    ASSERT_EQ(order.prompt().options_size(), 2);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], order.prompt().prompt_id(), {1, 0}, done), Response::RespOk);
    EXPECT_NE(players[0]->getZones().value(ZoneNames::HAND)->getCard(before[2]), nullptr);
    QList<int> expected = before.mid(3);
    expected << before[1] << before[0];
    EXPECT_EQ(library(players[0]), expected);

    // Shuffled or reordered by hand: undo is refused and nothing moves.
    Server_CardZone *deck = players[0]->getZones().value(ZoneNames::DECK);
    CardToMove move;
    move.set_card_id(0);
    GameEventStorage manual;
    ASSERT_EQ(players[0]->moveCard(manual, deck, {&move}, deck, deck->getCards().size() - 1, 0), Response::RespOk);
    const QList<int> shuffled = library(players[0]);
    EXPECT_EQ(undoResolve(players[0]), Response::RespContextError);
    EXPECT_EQ(library(players[0]), shuffled);
}

TEST_F(LibraryLookTest, AnAnswerAfterTheLibraryChangedIsRefusedAndMovesNothing)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Scry");
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const unsigned id = requestOf(ges).prompt().prompt_id();
    // Someone draws the top card by hand while the question is open.
    Server_CardZone *deck = players[0]->getZones().value(ZoneNames::DECK);
    CardToMove move;
    move.set_card_id(0);
    GameEventStorage manual;
    ASSERT_EQ(players[0]->moveCard(manual, deck, {&move}, players[0]->getZones().value(ZoneNames::HAND), 0, 0),
              Response::RespOk);
    const QList<int> now = library(players[0]);
    GameEventStorage done;
    EXPECT_NE(answer(players[0], id, {0}, done), Response::RespOk);
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_EQ(library(players[0]), now);
}

TEST_F(LibraryLookTest, ScryThenDrawDrawsTheCardAfterTheScryAndUndoesBoth)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Opt");
    const QList<int> before = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], requestOf(ges).prompt().prompt_id(), {0}, done), Response::RespOk); // bottom it
    EXPECT_NE(players[0]->getZones().value(ZoneNames::HAND)->getCard(before[1]), nullptr);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::DECK)->getCards().last()->getId(), before[0]);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(library(players[0]), before);
}

TEST_F(LibraryLookTest, ASmallLibraryLooksAtWhatIsThere)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Scry Three");
    Server_CardZone *deck = players[0]->getZones().value(ZoneNames::DECK);
    Server_CardZone *grave = players[0]->getZones().value(ZoneNames::GRAVE);
    while (deck->getCards().size() > 1) {
        CardToMove move;
        move.set_card_id(1);
        GameEventStorage manual;
        ASSERT_EQ(players[0]->moveCard(manual, deck, {&move}, grave, 0, 0), Response::RespOk);
    }
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(requestOf(ges).prompt().options_size(), 1);
}

TEST_F(LibraryLookTest, DigImprintIsAcceptedOnAPermanentAbilityAndASpell)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "DB$ Dig | DigNum$ 3 | ChangeNum$ All | DestinationZone$ Exile | Imprint$ True")),
              QStringList{});
    // a spell keeps the picked cards in the resolve's memory (CHOSEN-STATE)
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "SP$ Dig | DigNum$ 3 | ChangeNum$ All | DestinationZone$ Exile | Imprint$ True")),
              QStringList{});
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ Dig | DigNum$ 3 | ChangeNum$ All | Imprint$ False"))
                    .contains(QStringLiteral("param:Dig.Imprint")));
}

TEST_F(LibraryLookTest, DigExilesEveryLookedCardAndRemembersThemForTheNextLink)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Dig Exile");
    const QList<int> before = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    // Nothing to choose: the three cards are exiled, remembered, and the next link hands them to the hand.
    Server_CardZone *hand = players[0]->getZones().value(ZoneNames::HAND);
    for (int i = 0; i < 3; ++i) {
        EXPECT_NE(hand->getCard(before[i]), nullptr);
    }
    EXPECT_EQ(library(players[0]), before.mid(3));
}

TEST_F(LibraryLookTest, DigPutsThePickOntoTheBattlefieldTheRestInTheGraveyardAndShowsEveryCard)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Dig Field");
    const QList<int> before = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest pick = requestOf(ges);
    EXPECT_EQ(pick.prompt().max(), 1u);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], pick.prompt().prompt_id(), {1}, done), Response::RespOk);
    EXPECT_NE(players[0]->getZones().value(ZoneNames::TABLE)->getCard(before[1]), nullptr);
    EXPECT_NE(players[0]->getZones().value(ZoneNames::GRAVE)->getCard(before[0]), nullptr);
    EXPECT_NE(players[0]->getZones().value(ZoneNames::GRAVE)->getCard(before[2]), nullptr);
    EXPECT_EQ(library(players[0]), before.mid(3));
    const QList<Event_GameLogNotice> notices = noticesOf(done, Event_GameLogNotice::LIBRARY_LOOKED);
    ASSERT_FALSE(notices.isEmpty());
    EXPECT_TRUE(QString::fromStdString(notices.last().reason())
                    .contains(QStringLiteral("revealed Test Scry Three, Test Opt, Test Surveil")))
        << notices.last().reason();
    EXPECT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(library(players[0]), before);
}

TEST_F(LibraryLookTest, TargetedDigExilesTheCastersPickFaceDownAndUndoes)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Gonti Dig");
    Command_CreateArrow arrow;
    arrow.set_start_player_id(players[0]->getPlayerId());
    arrow.set_start_zone(ZoneNames::STACK);
    arrow.set_start_card_id(spell->getId());
    arrow.set_target_player_id(players[1]->getPlayerId());
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdCreateArrow(arrow, rc, ges), Response::RespOk);
    }
    const QList<int> before = library(players[1]);
    const QList<int> casterBefore = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    // The caster chooses from the opponent's top four.
    const Event_PromptRequest pick = requestOf(ges);
    EXPECT_EQ(pick.prompt().max(), 1u);
    EXPECT_TRUE(QString::fromStdString(pick.prompt().text()).contains(QStringLiteral("B's exile zone")))
        << pick.prompt().text();
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], pick.prompt().prompt_id(), {2}, done), Response::RespOk);
    Server_CardZone *exile = players[1]->getZones().value(ZoneNames::EXILE);
    ASSERT_EQ(exile->getCards().size(), 1);
    const Server_Card *exiled = exile->getCards().first();
    EXPECT_TRUE(exiled->getFaceDown());
    EXPECT_EQ(library(players[1]).size(), before.size() - 1);
    EXPECT_EQ(library(players[0]), casterBefore);
    // The rest went to the bottom; undo puts every card back where it was, the exiled one with its library id.
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage undone;
        EXPECT_EQ(players[0]->cmdUndoResolve(cmd, rc, undone), Response::RespOk);
        for (const auto &n : noticesOf(undone, Event_GameLogNotice::UNDO_RESOLVE_FAILED)) {
            ADD_FAILURE() << n.reason();
        }
    }
    EXPECT_EQ(library(players[1]), before);
    EXPECT_TRUE(exile->getCards().isEmpty());
}

TEST_F(LibraryLookTest, DigWithMayLookExilesFaceDownIntoTheOwnersExileAndUndoes)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Dig May Look");
    const QList<int> before = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    Server_CardZone *exile = players[0]->getZones().value(ZoneNames::EXILE);
    ASSERT_EQ(exile->getCards().size(), 2);
    for (const Server_Card *card : exile->getCards()) {
        EXPECT_TRUE(card->getFaceDown());
    }
    EXPECT_EQ(library(players[0]), before.mid(2));
    EXPECT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(library(players[0]), before);
}

TEST_F(LibraryLookTest, TargetedDigMayLookShowsTheExiledCardsToTheCasterOnly)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Dig May Look Target");
    Command_CreateArrow arrow;
    arrow.set_start_player_id(players[0]->getPlayerId());
    arrow.set_start_zone(ZoneNames::STACK);
    arrow.set_start_card_id(spell->getId());
    arrow.set_target_player_id(players[1]->getPlayerId());
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdCreateArrow(arrow, rc, ges), Response::RespOk);
    }
    const QList<int> before = library(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    Server_CardZone *exile = players[1]->getZones().value(ZoneNames::EXILE);
    ASSERT_EQ(exile->getCards().size(), 2);
    for (Server_Card *card : exile->getCards()) {
        EXPECT_TRUE(card->getFaceDown());
        EXPECT_TRUE(card->mayLookFaceDown(players[0]->getPlayerId())) << "the caster may look";
        EXPECT_FALSE(card->mayLookFaceDown(players[1]->getPlayerId())) << "not even the library's owner";
        EXPECT_FALSE(card->mayLookFaceDown(players[2]->getPlayerId()));
    }
    // The zone view shows the faces to the caster and card backs to everyone else.
    const auto namesFor = [&](Server_Player *viewer) {
        ServerInfo_Zone info;
        exile->getInfo(&info, viewer, false);
        QStringList names;
        for (const ServerInfo_Card &card : info.card_list()) {
            names.append(QString::fromStdString(card.name()));
        }
        return names;
    };
    QStringList faces;
    for (const Server_Card *card : exile->getCards()) {
        faces.append(card->getName());
    }
    EXPECT_EQ(namesFor(players[0]), faces);
    EXPECT_EQ(namesFor(players[1]), QStringList({QString(), QString()}));
    EXPECT_EQ(namesFor(players[2]), QStringList({QString(), QString()}));
    // The caster was also sent the faces right away (the move event hides them), nobody else was: first the looked
    // cards, then the exiled faces.
    const QList<Event_RevealCards> reveals = privateRevealsOf(ges, players[0]->getPlayerId());
    ASSERT_EQ(reveals.size(), 2);
    EXPECT_EQ(reveals.last().zone_name(), std::string(ZoneNames::EXILE));
    QStringList revealedNames;
    for (const ServerInfo_Card &card : reveals.last().cards()) {
        revealedNames.append(QString::fromStdString(card.name()));
    }
    // The exile zone stacks each moved card on top, so only the set is the looked order.
    EXPECT_EQ(revealedNames.size(), faces.size());
    for (const QString &name : faces) {
        EXPECT_TRUE(revealedNames.contains(name)) << name.toStdString();
    }
    EXPECT_TRUE(privateRevealsOf(ges, players[1]->getPlayerId()).isEmpty());
    // Undo puts the cards back and drops the look permission with the zone change.
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(library(players[1]), before);
    EXPECT_TRUE(exile->getCards().isEmpty());
    for (const Server_Card *card : players[1]->getZones().value(ZoneNames::DECK)->getCards()) {
        EXPECT_FALSE(card->mayLookFaceDown(players[0]->getPlayerId()));
    }
}

TEST_F(LibraryLookTest, ForceRevealToControllerShowsTheLookedCardsToTheCaster)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Dig Force Reveal");
    Command_CreateArrow arrow;
    arrow.set_start_player_id(players[0]->getPlayerId());
    arrow.set_start_zone(ZoneNames::STACK);
    arrow.set_start_card_id(spell->getId());
    arrow.set_target_player_id(players[1]->getPlayerId());
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdCreateArrow(arrow, rc, ges), Response::RespOk);
    }
    Server_CardZone *opponentDeck = players[1]->getZones().value(ZoneNames::DECK);
    QStringList topNames;
    for (int i = 0; i < 2 && i < opponentDeck->getCards().size(); ++i) {
        topNames.append(opponentDeck->getCards().at(i)->getName());
    }
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest pick = requestOf(ges);
    ASSERT_NE(pick.prompt().prompt_id(), 0u) << "the targeted opponent picks";
    GameEventStorage done;
    ASSERT_EQ(answer(players[1], pick.prompt().prompt_id(), {0}, done), Response::RespOk);
    // Choser$ Targeted: the opponent picked, but the caster is the one ForceRevealToController$ shows the cards to.
    const QList<Event_RevealCards> toCaster = privateRevealsOf(done, players[0]->getPlayerId());
    ASSERT_EQ(toCaster.size(), 1);
    QStringList revealedNames;
    for (const ServerInfo_Card &card : toCaster.first().cards()) {
        revealedNames.append(QString::fromStdString(card.name()));
    }
    EXPECT_EQ(revealedNames, topNames);
    EXPECT_TRUE(privateRevealsOf(done, players[1]->getPlayerId()).isEmpty());
}

TEST_F(LibraryLookTest, DigTappedPutsThePickOntoTheBattlefieldTappedAndUndoes)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Dig Tapped");
    const QList<int> before = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const QList<int> after = library(players[0]);
    GameEventStorage done;
    if (pendingId() != 0) {
        const Event_PromptRequest pick = requestOf(ges);
        ASSERT_EQ(answer(players[0], pick.prompt().prompt_id(), {0}, done), Response::RespOk);
    }
    Server_CardZone *table = players[0]->getZones().value(ZoneNames::TABLE);
    ASSERT_EQ(table->getCards().size(), 1);
    EXPECT_TRUE(table->getCards().first()->getTapped());
    EXPECT_EQ(library(players[0]), before.mid(3));
    EXPECT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(library(players[0]), before);
    EXPECT_TRUE(table->getCards().isEmpty());
}

TEST_F(LibraryLookTest, DigChoserOpponentAsksOneOpponentToPickAndUndoes)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Dig Opponent");
    const QList<int> before = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    // Two opponents: the caster first picks which one makes the choice.
    const Event_PromptRequest ask = requestOf(ges);
    ASSERT_NE(ask.prompt().prompt_id(), 0u);
    GameEventStorage second;
    ASSERT_EQ(answer(players[0], ask.prompt().prompt_id(), {0}, second), Response::RespOk);
    const Event_PromptRequest pick = requestOf(second);
    ASSERT_NE(pick.prompt().prompt_id(), 0u);
    GameEventStorage done;
    ASSERT_EQ(answer(players[1], pick.prompt().prompt_id(), {0}, done), Response::RespOk);
    // The opponent's pick left the caster's library and went to the caster's exile.
    EXPECT_EQ(library(players[0]).size(), before.size() - 1);
    Server_CardZone *exile = players[0]->getZones().value(ZoneNames::EXILE);
    ASSERT_EQ(exile->getCards().size(), 1);
    EXPECT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(library(players[0]), before);
    EXPECT_TRUE(exile->getCards().isEmpty());
}

} // namespace

TEST_F(LibraryLookTest, DigNumFromAnExpressionLooksAtThatManyCardsAndUndoes)
{
    using rules::checkAbilityLink;
    const QMap<QString, QString> svars{{"X", "Count$xPaid"}, {"Y", "Count$ValidHand Card.YouCtrl"}};
    EXPECT_EQ(checkAbilityLink(rules::ScriptAbility::parse("SP$ Dig | DigNum$ Y | ChangeNum$ 1 | NoReveal$ True"),
                               false, &svars),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(rules::ScriptAbility::parse("SP$ Dig | DigNum$ X | ChangeNum$ 1 | NoReveal$ True"),
                               false, &svars),
              QStringList{});
    // Without the SVars (or with a form the server can't read) the amount stays manual.
    EXPECT_TRUE(checkAbilityLink(rules::ScriptAbility::parse("SP$ Dig | DigNum$ Y | ChangeNum$ 1 | NoReveal$ True"))
                    .contains(QStringLiteral("expr:Dig.DigNum")));
    const QMap<QString, QString> unknown{{"Z", "Count$Intensity"}};
    EXPECT_TRUE(checkAbilityLink(rules::ScriptAbility::parse("SP$ Dig | DigNum$ Z | ChangeNum$ 1 | NoReveal$ True"),
                                 false, &unknown)
                    .contains(QStringLiteral("expr:Dig.DigNum")));

    startGame();
    Server_Card *spell = cast(players[0], "Test Dig X");
    const int handSize = 4; // X is Number$3/Plus.1
    const QList<int> before = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest pick = requestOf(ges);
    EXPECT_EQ(pick.prompt().options_size(), handSize);
    GameEventStorage second;
    ASSERT_EQ(answer(players[0], pick.prompt().prompt_id(), {0}, second), Response::RespOk);
    {
        const Event_PromptRequest order = requestOf(second);
        ASSERT_EQ(order.prompt().options_size(), handSize - 1);
        GameEventStorage done;
        ASSERT_EQ(answer(players[0], order.prompt().prompt_id(), {2, 1, 0}, done), Response::RespOk);
        EXPECT_EQ(library(players[0]).size(), before.size() - 1);
        GameEventStorage undone;
        EXPECT_EQ(undoResolve(players[0]), Response::RespOk);
        EXPECT_EQ(library(players[0]), before);
    }
}

TEST_F(LibraryLookTest, RealDigScriptsReadTheirNumberFromTheBoardWhenTheCardsFolderIsSet)
{
    const QByteArray folder = qgetenv("FORGE_CARDSFOLDER");
    if (folder.isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER is not set";
    }
    for (const char *path : {"c/cream_of_the_crop.txt", "a/animists_awakening.txt", "g/garruks_harbinger.txt"}) {
        QFile file(QString::fromLocal8Bit(folder) + QLatin1Char('/') + QLatin1String(path));
        ASSERT_TRUE(file.open(QIODevice::ReadOnly)) << path;
        server.library.addScript(QString::fromLatin1(path), QString::fromUtf8(file.readAll()));
    }
    for (const char *name : {"Cream of the Crop", "Animist's Awakening", "Garruk's Harbinger"}) {
        const auto script = server.library.find(QString::fromLatin1(name)).script;
        ASSERT_NE(script, nullptr) << name;
        const rules::FaceSupport support = rules::checkSupport(script->faces.first());
        for (const rules::AbilitySupport &ab : support.abilities) {
            EXPECT_FALSE(ab.reasons.contains(QStringLiteral("expr:Dig.DigNum")))
                << name << ": " << ab.reasons.join(", ").toStdString();
        }
    }
}

TEST_F(LibraryLookTest, DigChoserTargetedAsksTheTargetedPlayerAndUndoes)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Dig Targeted");
    Command_CreateArrow arrow;
    arrow.set_start_player_id(players[0]->getPlayerId());
    arrow.set_start_zone(ZoneNames::STACK);
    arrow.set_start_card_id(spell->getId());
    arrow.set_target_player_id(players[1]->getPlayerId());
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdCreateArrow(arrow, rc, ges), Response::RespOk);
    }
    const QList<int> targetBefore = library(players[1]);
    const QList<int> casterBefore = library(players[0]);
    const int oppHandBefore = players[1]->getZones().value(ZoneNames::HAND)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    const unsigned pid = game->getPendingResolve()->promptId;
    EXPECT_EQ(game->getPendingResolve()->spec.responderId, players[1]->getPlayerId());
    // Caster cannot answer a prompt owned by the targeted player.
    GameEventStorage wrongPlayer;
    EXPECT_NE(answer(players[0], pid, {0}, wrongPlayer), Response::RespOk);

    GameEventStorage done;
    ASSERT_EQ(answer(players[1], pid, {1}, done), Response::RespOk);
    Server_CardZone *oppHand = players[1]->getZones().value(ZoneNames::HAND);
    Server_CardZone *oppGrave = players[1]->getZones().value(ZoneNames::GRAVE);
    EXPECT_EQ(oppHand->getCards().size(), oppHandBefore + 1);
    EXPECT_NE(oppHand->getCard(targetBefore[1]), nullptr);
    EXPECT_NE(oppGrave->getCard(targetBefore[0]), nullptr);
    EXPECT_NE(oppGrave->getCard(targetBefore[2]), nullptr);
    EXPECT_EQ(library(players[1]), targetBefore.mid(3));
    EXPECT_EQ(library(players[0]), casterBefore);

    EXPECT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(library(players[1]), targetBefore);
    EXPECT_EQ(oppHand->getCards().size(), oppHandBefore);
    EXPECT_TRUE(oppGrave->getCards().isEmpty());
}

TEST_F(LibraryLookTest, SurveilWithAComputedAmountLooksAtThatManyCards)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Surveil X");
    const QList<int> before = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest look = requestOf(ges);
    ASSERT_EQ(look.prompt().options_size(), 3);
    GameEventStorage second;
    ASSERT_EQ(answer(players[0], look.prompt().prompt_id(), {2}, second), Response::RespOk);
    const Event_PromptRequest order = requestOf(second); // the two cards left stay on top: put them in order
    ASSERT_EQ(order.prompt().options_size(), 2);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], order.prompt().prompt_id(), {0, 1}, done), Response::RespOk);
    EXPECT_EQ(library(players[0]).size(), before.size() - 1);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::GRAVE)->getCards().size(), 2); // the spell and the one sent there
}

TEST_F(LibraryLookTest, SurveilWithAComputedAmountOfZeroDoesNothing)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Surveil Zero");
    const QList<int> before = library(players[0]);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespOk); // a computed 0 looks at nothing
    EXPECT_EQ(requestOf(ges).prompt().options_size(), 0);
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_EQ(library(players[0]), before);
}

TEST_F(LibraryLookTest, DigToBattlefieldManualCardStillEntersAndEmitsPartialNotice)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Dig Field");
    Server_CardZone *deck = players[0]->getZones().value(ZoneNames::DECK);
    Server_CardZone *hand = players[0]->getZones().value(ZoneNames::HAND);
    int walkerIdx = -1;
    int walkerId = -1;
    for (int i = 0; i < deck->getCards().size(); ++i) {
        if (deck->getCards()[i]->getName() == QStringLiteral("Test Walker")) {
            walkerIdx = i;
            walkerId = deck->getCards()[i]->getId();
            break;
        }
    }
    ASSERT_GE(walkerIdx, 0);
    {
        CardToMove toHand;
        toHand.set_card_id(walkerIdx);
        GameEventStorage tmp;
        ASSERT_EQ(players[0]->moveCard(tmp, deck, {&toHand}, hand, 0, 0), Response::RespOk);
        CardToMove toTop;
        toTop.set_card_id(walkerId);
        GameEventStorage tmp2;
        ASSERT_EQ(players[0]->moveCard(tmp2, hand, {&toTop}, deck, 0, 0), Response::RespOk);
    }
    ASSERT_EQ(deck->getCards().first()->getName(), QStringLiteral("Test Walker"));
    const int topId = deck->getCards().first()->getId();

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest pick = requestOf(ges);
    ASSERT_EQ(pick.prompt().options_size(), 3);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], pick.prompt().prompt_id(), {0}, done), Response::RespOk);

    EXPECT_NE(players[0]->getZones().value(ZoneNames::TABLE)->getCard(topId), nullptr);
    const QList<Event_GameLogNotice> notices = noticesOf(done, Event_GameLogNotice::CARD_PARTIALLY_RESOLVED);
    ASSERT_FALSE(notices.isEmpty());
    EXPECT_EQ(QString::fromStdString(notices.last().card_name()), QStringLiteral("Test Walker"));
    EXPECT_TRUE(QString::fromStdString(notices.last().reason()).contains(QStringLiteral("resolve its entry by hand")))
        << notices.last().reason();
    EXPECT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(players[0]->getZones().value(ZoneNames::TABLE)->getCards().isEmpty());
}
