/** @file discover_test.cpp
 *  @brief Tests for Discover N: the support check, the cast-or-hand prompt, where the found and exiled cards go, the
 *         random bottom order, no match, automation off and undo. Made-up cards drive the mechanics; the real Forge
 *         scripts of three Discover cards (FORGE_CARDSFOLDER, skipped when unset) are checked and one is resolved.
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

#include <algorithm>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_closed.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <QFile>
#include <QProcessEnvironment>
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
    {"disc3", "Name:Test Discover 3\nManaCost:G\nTypes:Sorcery\nA:SP$ Discover | Num$ 3\n"},
    {"disc0", "Name:Test Discover 0\nManaCost:G\nTypes:Sorcery\nA:SP$ Discover | Num$ 0\n"},
    {"forest", "Name:Test Forest\nTypes:Basic Land Forest\n"},
    {"cheap", "Name:Test Cheap\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"big", "Name:Test Big\nManaCost:4 G G\nTypes:Creature Wurm\nPT:6/6\n"},
    {"watcher", "Name:Test Cast Watcher\nManaCost:5\nTypes:Artifact\n"
                "T:Mode$ SpellCast | ValidCard$ Card | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
};

const char *kRealFiles[][2] = {
    {"t/trumpeting_carnosaur.txt", "carnosaur"},
    {"c/chimil_the_inner_sun.txt", "chimil"},
    {"h/hidden_nursery.txt", "nursery"},
};

QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

std::string makeDeck(bool withCarnosaur)
{
    DeckList deck;
    for (const char *name : {"Test Discover 3", "Test Discover 0", "Test Cast Watcher"}) {
        deck.addCard(name, "main");
    }
    if (withCarnosaur) {
        deck.addCard("Trumpeting Carnosaur", "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Forest", "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Big", "main");
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Test Cheap", "main");
    }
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

class DiscoverTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    bool automate = true;

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        for (const auto &real : kRealFiles) {
            const QString text = realScript(real[0]);
            if (!text.isEmpty()) {
                server.library.addScript(real[1], text);
            }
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
            cmd.set_deck(makeDeck(static_cast<bool>(server.library.find("Trumpeting Carnosaur"))));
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

    /// Puts a card called names[i] at library index i, for each i in turn (the cards above stay untouched).
    static void arrange(Server_Player *player, const QStringList &names)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        for (int i = 0; i < names.size(); ++i) {
            const QList<Server_Card *> cards = deck->getCards();
            int from = -1;
            for (int j = i; j < cards.size(); ++j) {
                if (cards[j]->getName() == names[i]) {
                    from = j;
                    break;
                }
            }
            ASSERT_GE(from, 0) << names[i].toStdString();
            if (from == i) {
                continue;
            }
            CardToMove move;
            move.set_card_id(from);
            GameEventStorage ges;
            ASSERT_EQ(player->moveCard(ges, deck, {&move}, deck, i, 0), Response::RespOk);
        }
    }

    /// Moves the first card called @p name from the library to the battlefield.
    static Server_Card *placeOnTable(Server_Player *player, const QString &name)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *table = player->getZones().value(ZoneNames::TABLE);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() != name) {
                continue;
            }
            CardToMove move;
            move.set_card_id(i);
            GameEventStorage ges;
            EXPECT_EQ(player->moveCard(ges, deck, {&move}, table, 0, 0), Response::RespOk);
            for (Server_Card *moved : table->getCards()) {
                if (moved->getName() == name) {
                    return moved;
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// The trigger offers sitting on @p player's stack (an activated ability token is not one).
    static QList<Server_Card *> offers(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger() && !card->isOfferedAbility()) {
                result.append(card);
            }
        }
        return result;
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

    static Response::ResponseCode answer(Server_Player *player,
                                         unsigned promptId,
                                         std::initializer_list<unsigned> options,
                                         GameEventStorage &ges)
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


} // namespace

TEST_F(DiscoverTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ Discover | Num$ 5")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ Discover | Num$ 0")), QStringList{});
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ Discover | Num$ X")).contains(QStringLiteral("expr:Discover.Num")));
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ Discover | Num$ 3 | Defined$ Opponent"))
                    .contains(QStringLiteral("discover:player")));
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ Discover | Num$ 3 | Mystery$ True")).isEmpty());
    EXPECT_NE(EffectHandlerRegistry::instance().find(QStringLiteral("Discover")), nullptr);
}

TEST_F(DiscoverTest, CastTheFoundCardAndTheRestGoToTheBottom)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Discover 3");
    arrange(players[0], {"Test Big", "Test Forest", "Test Cheap", "Test Cheap"});
    const QList<int> before = library(players[0]);
    std::vector<std::string> names; // the top three, as the reveal should list them
    for (int i = 0; i < 3; ++i) {
        names.push_back(players[0]
                            ->getZones()
                            .value(ZoneNames::DECK)
                            ->getCards()
                            .at(i)
                            ->getName()
                            .toStdString()); // by position: the library is hidden
    }
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest ask = requestOf(ges);
    EXPECT_EQ(ask.prompt().kind(), ServerInfo_Prompt::PICK_MODE);
    ASSERT_EQ(ask.prompt().options_size(), 2);
    EXPECT_EQ(library(players[0]), before); // nothing moves until answered
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], ask.prompt().prompt_id(), {0}, done), Response::RespOk);
    EXPECT_NE(players[0]->getZones().value(ZoneNames::STACK)->getCard(before[2]), nullptr);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::HAND)->getCard(before[2]), nullptr);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::EXILE)->getCards().size(), 0); // nothing is left in exile
    QList<int> expected = before.mid(3);
    expected << before[0] << before[1];
    EXPECT_EQ(library(players[0]), expected);
    const auto notices = noticesOf(done, Event_GameLogNotice::DIG_UNTIL);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_EQ(notices[0].value(), 3);
    EXPECT_NE(notices[0].reason().find("Test Forest"), std::string::npos); // the exile is public
    // cockatrice-commander#636: the revealed cards themselves, top first, so clients can show them.
    ASSERT_EQ(notices[0].revealed_cards_size(), 3);
    for (int i = 0; i < 3; ++i) {
        EXPECT_EQ(notices[0].revealed_cards(i).id(), before[i]);
        EXPECT_EQ(notices[0].revealed_cards(i).name(), names[i]);
    }
    EXPECT_EQ(notices[0].card_id(), notices[0].revealed_cards(2).id()); // the found card
    EXPECT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(library(players[0]), before);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::STACK)->getCard(before[2]), nullptr);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::EXILE)->getCards().size(), 0);
}

TEST_F(DiscoverTest, ACastByDiscoverOffersSpellCastTriggers)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(placeOnTable(p, "Test Cast Watcher"), nullptr);
    Server_Card *spell = cast(p, "Test Discover 3");
    arrange(p, {"Test Big", "Test Forest", "Test Cheap", "Test Cheap"});
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    const Event_PromptRequest ask = requestOf(ges);
    ASSERT_TRUE(ask.has_prompt());
    GameEventStorage done;
    ASSERT_EQ(answer(p, ask.prompt().prompt_id(), {0}, done), Response::RespOk);
    int watchers = 0;
    for (const Server_Card *offer : offers(p)) {
        watchers += offer->getName() == QStringLiteral("Test Cast Watcher") ? 1 : 0;
    }
    EXPECT_EQ(watchers, 1) << "whenever you cast a spell fires for the discovered cast";
    // The offer is kept with the cast: undoing the discover takes it back.
    EXPECT_EQ(undoResolve(p), Response::RespOk);
    watchers = 0;
    for (const Server_Card *offer : offers(p)) {
        watchers += offer->getName() == QStringLiteral("Test Cast Watcher") ? 1 : 0;
    }
    EXPECT_EQ(watchers, 0) << "undo withdraws the cast's trigger";
}

TEST_F(DiscoverTest, PutTheFoundCardIntoTheHand)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Discover 3");
    arrange(players[0], {"Test Cheap", "Test Big"});
    const QList<int> before = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest ask = requestOf(ges);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], ask.prompt().prompt_id(), {1}, done), Response::RespOk);
    EXPECT_NE(players[0]->getZones().value(ZoneNames::HAND)->getCard(before[0]), nullptr);
    EXPECT_EQ(library(players[0]), before.mid(1));
    EXPECT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(library(players[0]), before);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::HAND)->getCard(before[0]), nullptr);
}

TEST_F(DiscoverTest, NothingToFindExilesTheWholeLibraryAndPutsItBack)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Discover 0"); // every nonland card costs more than 0
    const QList<int> before = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(pendingId(), 0u); // there is nothing to choose
    QList<int> after = library(players[0]);
    QList<int> a = after, b = before;
    std::sort(a.begin(), a.end());
    std::sort(b.begin(), b.end());
    EXPECT_EQ(a, b);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::EXILE)->getCards().size(), 0);
    EXPECT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(library(players[0]), before);
}

TEST_F(DiscoverTest, AutomationOffMovesNothing)
{
    automate = false;
    startGame();
    Server_Card *spell = cast(players[0], "Test Discover 3");
    arrange(players[0], {"Test Big", "Test Cheap"});
    const QList<int> before = library(players[0]);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_FALSE(requestOf(ges).has_prompt());
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_EQ(library(players[0]), before);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::EXILE)->getCards().size(), 0);
}

TEST_F(DiscoverTest, TheRealDiscoverCardsAreAutomated)
{
    if (realScript("t/trumpeting_carnosaur.txt").isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    for (const auto &real : kRealFiles) {
        const rules::CardScript script = rules::CardScript::parse(realScript(real[0]));
        ASSERT_FALSE(script.faces.isEmpty()) << real[0];
        const rules::CardFace &face = script.faces[0];
        int found = 0;
        QList<rules::ScriptAbility> links = face.abilities;
        for (const QString &value : face.svars) {
            links.append(rules::ScriptAbility::parse(value));
        }
        for (const rules::ScriptAbility &link : links) {
            if (link.api == QLatin1String("Discover")) {
                ++found;
                EXPECT_EQ(rules::checkAbilityLink(link, false, &face.svars), QStringList{}) << real[0];
            }
        }
        EXPECT_EQ(found, 1) << real[0];
    }
}

TEST_F(DiscoverTest, TheRealEntersTriggerDiscoversFive)
{
    if (realScript("t/trumpeting_carnosaur.txt").isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Player *p = players[0];
    Server_CardZone *deck = p->getZones().value(ZoneNames::DECK);
    arrange(p, {"Test Big", "Test Forest", "Test Cheap"});
    const QList<int> before = library(p);
    // The creature enters from the library's top-most Carnosaur; the offered trigger is resolved from the stack.
    int index = -1;
    for (int i = 0; i < deck->getCards().size(); ++i) {
        if (deck->getCards()[i]->getName() == "Trumpeting Carnosaur") {
            index = i;
        }
    }
    ASSERT_GE(index, 3);
    CardToMove move;
    move.set_card_id(index);
    GameEventStorage toHand;
    ASSERT_EQ(p->moveCard(toHand, deck, {&move}, p->getZones().value(ZoneNames::HAND), 0, 0), Response::RespOk);
    Server_Card *carnosaur = p->getZones().value(ZoneNames::HAND)->getCards().first();
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_MoveCard::ext);
    cmd->set_start_player_id(p->getPlayerId());
    cmd->set_start_zone(ZoneNames::HAND);
    cmd->mutable_cards_to_move()->add_card()->set_card_id(carnosaur->getId());
    cmd->set_target_player_id(p->getPlayerId());
    cmd->set_target_zone(ZoneNames::TABLE);
    cmd->set_x(0);
    cmd->set_y(0);
    ResponseContainer commandRc(0);
    GameEventStorage moveEvents;
    ASSERT_EQ(p->processGameCommand(command, commandRc, moveEvents), Response::RespOk);
    moveEvents.sendToGame(game);
    Server_Card *offer = nullptr;
    for (Server_Card *card : p->getZones().value(ZoneNames::STACK)->getCards()) {
        if (card->isOfferedTrigger()) {
            offer = card;
        }
    }
    ASSERT_NE(offer, nullptr) << "the enters trigger is offered";
    const QList<int> beforeResolve = library(p);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, offer, ges), Response::RespOk);
    const Event_PromptRequest ask = requestOf(ges);
    ASSERT_TRUE(ask.has_prompt());
    EXPECT_EQ(ask.prompt().kind(), ServerInfo_Prompt::PICK_MODE);
    GameEventStorage done;
    ASSERT_EQ(answer(p, ask.prompt().prompt_id(), {1}, done), Response::RespOk);
    // Test Big costs 6, so it is skipped with the forest; the cheap card (cost 2) is the one found.
    EXPECT_NE(p->getZones().value(ZoneNames::HAND)->getCard(beforeResolve[2]), nullptr);
    EXPECT_EQ(library(p), QList<int>(beforeResolve.mid(3)) << beforeResolve[0] << beforeResolve[1]);
    EXPECT_EQ(undoResolve(p), Response::RespOk);
    EXPECT_EQ(library(p), beforeResolve);
}
