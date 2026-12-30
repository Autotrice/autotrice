/** @file g6_l4_late_unless_pause_test.cpp
 *  @brief review-G6-L4: a chain holding a late unless (an UnlessCost$ that prices a card an earlier link picked) may
 * pause for a later question, and a pause taken before the late unless carries it into the resumed segment. Made-up
 *         scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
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
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_inc_counter.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/choose_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

/// Returns the lowest number unless the test queued draws: then each call takes the next one, so a number drawn
/// twice by mistake is visible as a different value.
class QuietRng : public RNG_Abstract
{
public:
    QList<unsigned int> queued;
    unsigned int rand(int min, int) override
    {
        return queued.isEmpty() ? static_cast<unsigned int>(min) : queued.takeFirst();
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
    {"bear", "Name:Test Bear\nManaCost:2\nTypes:Creature Bear\nPT:2/2\n"},
    // Put a creature from hand onto the battlefield, draw one, gain 2 life unless you pay that creature's mana cost
    // (a late unless: it prices the card the first link picks), then scry 1: the scry waits for the draw.
    {"flashscry", "Name:Test Flash Scry\nManaCost:U\nTypes:Sorcery\n"
                  "A:SP$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ Creature | ChangeNum$ 1 | "
                  "Hidden$ True | Mandatory$ True | RememberChanged$ True | SubAbility$ DBDraw\n"
                  "SVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ 1 | SubAbility$ DBLife\n"
                  "SVar:DBLife:DB$ GainLife | LifeAmount$ 2 | UnlessCost$ DefinedCost_Remembered | "
                  "UnlessPayer$ You | SubAbility$ DBScry\n"
                  "SVar:DBScry:DB$ Scry | ScryNum$ 1 | SubAbility$ DBCleanup\n"
                  "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    // The same links with the scry before the late unless: the pause comes first, so the resumed segment has to
    // carry the late unless and the card it prices.
    {"scryflash", "Name:Test Scry Flash\nManaCost:U\nTypes:Sorcery\n"
                  "A:SP$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ Creature | ChangeNum$ 1 | "
                  "Hidden$ True | Mandatory$ True | RememberChanged$ True | SubAbility$ DBDraw\n"
                  "SVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ 1 | SubAbility$ DBScry\n"
                  "SVar:DBScry:DB$ Scry | ScryNum$ 1 | SubAbility$ DBLife\n"
                  "SVar:DBLife:DB$ GainLife | LifeAmount$ 2 | UnlessCost$ DefinedCost_Remembered | "
                  "UnlessPayer$ You | SubAbility$ DBCleanup\n"
                  "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    // The late unless moves the remembered creature from the battlefield, but the creature only enters when the
    // first link's steps run: the link reads the planned battlefield, and declining moves it to the graveyard.
    {"flashzone", "Name:Test Flash Zone\nManaCost:U\nTypes:Sorcery\n"
                  "A:SP$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ Creature | ChangeNum$ 1 | "
                  "Hidden$ True | Mandatory$ True | RememberChanged$ True | SubAbility$ DBDraw\n"
                  "SVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ 1 | SubAbility$ DBBounce\n"
                  "SVar:DBBounce:DB$ ChangeZone | Defined$ Remembered | Origin$ Battlefield | Destination$ Graveyard | "
                  "UnlessCost$ DefinedCost_Remembered | UnlessPayer$ You | SubAbility$ DBScry\n"
                  "SVar:DBScry:DB$ Scry | ScryNum$ 1 | SubAbility$ DBCleanup\n"
                  "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    // Shaped like Become Anonymous: a creature from hand is remembered and enters, then the top two library cards are
    // exiled face down and remembered. The ExileAll link moves only the remembered card on the battlefield (the
    // entering creature is planned there), skipping the two remembered cards already in exile; Cloak cloaks all three.
    {"anon", "Name:Test Anonymous\nManaCost:2 U U\nTypes:Instant\n"
             "A:SP$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ Creature | ChangeNum$ 1 | "
             "Hidden$ True | Mandatory$ True | RememberChanged$ True | SubAbility$ DBDig\n"
             "SVar:DBDig:DB$ Dig | Defined$ You | DigNum$ 2 | ChangeNum$ All | NoReveal$ True | NoLooking$ True | "
             "DestinationZone$ Exile | ExileFaceDown$ True | RememberChanged$ True | SubAbility$ DBExileAll\n"
             "SVar:DBExileAll:DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | Defined$ Remembered | "
             "SubAbility$ DBCloak\n"
             "SVar:DBCloak:DB$ Cloak | Defined$ Remembered | Tapped$ True | Shuffle$ True | SubAbility$ DBCleanup\n"
             "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (const char *name : {"Test Flash Scry", "Test Scry Flash", "Test Flash Zone", "Test Anonymous"}) {
        deck.addCard(name, "main");
    }
    return deck.writeToString_Native().toStdString();
}

class G6L4Game : public ::testing::Test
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

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }

    Response::ResponseCode answer(unsigned option, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(pendingId());
        cmd.add_option(option);
        ResponseContainer rc(0);
        return players[0]->cmdPromptResponse(cmd, rc, ges);
    }

    /// Puts @p count bears in the first player's hand (the opening hand isn't drawn here).
    void fillHand(int count)
    {
        for (int i = 0; i < count; ++i) {
            const QList<Server_Card *> cards = zone(players[0], ZoneNames::DECK)->getCards();
            int index = 0;
            while (index < cards.size() && cards[index]->getName() != QLatin1String("Test Bear")) {
                ++index;
            }
            ASSERT_LT(index, cards.size());
            CardToMove move;
            move.set_card_id(index);
            GameEventStorage ges;
            ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::DECK), {&move},
                                           zone(players[0], ZoneNames::HAND), 0, 0),
                      Response::RespOk);
        }
    }

    static QString noticeText(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }
};

int handSize(Server_Player *p)
{
    return p->getZones().value(ZoneNames::HAND)->getCards().size();
}

QList<int> libraryIds(Server_Player *p)
{
    QList<int> ids;
    for (const Server_Card *card : p->getZones().value(ZoneNames::DECK)->getCards()) {
        ids << card->getId();
    }
    return ids;
}

QString optionKeys(const PendingResolve *pending)
{
    QStringList keys;
    for (const PromptOption &option : pending->spec.options) {
        keys << option.key;
    }
    return keys.join(QLatin1Char(','));
}

/// The question's options name card @p id (a card option's key is `c<id>`).
bool offers(const PendingResolve *pending, int id)
{
    for (const PromptOption &option : pending->spec.options) {
        if (option.key == QStringLiteral("c%1").arg(id)) {
            return true;
        }
    }
    return false;
}

/// Starts @p name with one bear in hand (the hidden pick has one card, so it isn't asked) and resolves it.
#define START_SPELL(name)                                                                                              \
    startGame();                                                                                                       \
    fillHand(1);                                                                                                       \
    Server_Card *spell = put(players[0], QStringLiteral(name), ZoneNames::STACK);                                      \
    ASSERT_NE(spell, nullptr);                                                                                         \
    const QList<int> library = libraryIds(players[0]);                                                                 \
    ASSERT_GE(library.size(), 3);                                                                                      \
    const int bear = zone(players[0], ZoneNames::HAND)->getCards().first()->getId();                                   \
    {                                                                                                                  \
        GameEventStorage ges;                                                                                          \
        ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();                 \
        ASSERT_NE(game->getPendingResolve(), nullptr) << noticeText(ges).toStdString();                                \
    }

int lifeOf(Server_Player *player)
{
    return player->getCounters().value(0)->getCount();
}

bool onTable(Server_Player *p, int id)
{
    for (const Server_Card *card : p->getZones().value(ZoneNames::TABLE)->getCards()) {
        if (card->getId() == id) {
            return true;
        }
    }
    return false;
}

/// The late unless asks its payer when the plan reaches it; the scry after it waits for the draw before it, so the
/// The late unless comes first in chain order and asks before anything runs; once answered, the scry after it
/// pauses, so it shows the library the draw leaves (CR 608.2c), not the card the draw is about to take.
TEST_F(G6L4Game, AScryAfterALateUnlessPausesAndSeesTheLibraryTheDrawLeaves)
{
    START_SPELL("Test Flash Scry");
    ASSERT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::UnlessPay);
    EXPECT_EQ(handSize(players[0]), 1) << "nothing runs before the unless is answered";
    const int life = lifeOf(players[0]);
    GameEventStorage declined;
    ASSERT_EQ(answer(1, declined), Response::RespOk) << noticeText(declined).toStdString();
    const PendingResolve *scry = game->getPendingResolve();
    ASSERT_NE(scry, nullptr) << "the scry is asked after the draw; notice: " << noticeText(declined).toStdString();
    ASSERT_NE(scry->spec.kind, PromptSpec::UnlessPay);
    EXPECT_EQ(handSize(players[0]), 1) << "the bear left the hand and the draw ran before the scry was asked";
    EXPECT_TRUE(onTable(players[0], bear));
    EXPECT_EQ(lifeOf(players[0]), life + 2) << "declined: the effect happened before the pause";
    EXPECT_EQ(libraryIds(players[0]), library.mid(1));
    ASSERT_EQ(scry->spec.options.size(), 1) << optionKeys(scry).toStdString();
    EXPECT_TRUE(offers(scry, library.at(1))) << optionKeys(scry).toStdString();
    EXPECT_FALSE(offers(scry, library.at(0))) << "not the card the draw took: " << optionKeys(scry).toStdString();
    GameEventStorage bottomed;
    ASSERT_EQ(answer(0, bottomed), Response::RespOk) << noticeText(bottomed).toStdString();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(libraryIds(players[0]).last(), library.at(1)) << "the scried card went to the bottom";

    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk) << noticeText(undo).toStdString();
    EXPECT_EQ(handSize(players[0]), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().first()->getId(), bear);
    EXPECT_EQ(libraryIds(players[0]), library);
    EXPECT_EQ(lifeOf(players[0]), life);
    ASSERT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().first()->getId(), spell->getId());
}

/// The pause comes first (the scry waits for the draw before it); the late unless after it is carried into the
/// resumed segment with the card it prices, and asks its payer there.
TEST_F(G6L4Game, APauseBeforeTheLateUnlessCarriesItAndTheCardItPrices)
{
    START_SPELL("Test Scry Flash");
    const PendingResolve *scry = game->getPendingResolve();
    ASSERT_NE(scry->spec.kind, PromptSpec::UnlessPay) << "the scry comes first, in chain order";
    EXPECT_EQ(handSize(players[0]), 1) << "the draw ran before the pause";
    EXPECT_TRUE(onTable(players[0], bear));
    EXPECT_TRUE(offers(scry, library.at(1))) << optionKeys(scry).toStdString();
    const int life = lifeOf(players[0]);
    GameEventStorage bottomed;
    ASSERT_EQ(answer(0, bottomed), Response::RespOk) << noticeText(bottomed).toStdString();
    const PendingResolve *unless = game->getPendingResolve();
    ASSERT_NE(unless, nullptr) << "the late unless asks after the pause: " << noticeText(bottomed).toStdString();
    ASSERT_EQ(unless->spec.kind, PromptSpec::UnlessPay);
    EXPECT_TRUE(unless->spec.text.contains(QStringLiteral("{2}")))
        << "priced from the carried bear: " << unless->spec.text.toStdString();
    GameEventStorage declined;
    ASSERT_EQ(answer(1, declined), Response::RespOk) << noticeText(declined).toStdString();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(lifeOf(players[0]), life + 2);
    EXPECT_EQ(libraryIds(players[0]).last(), library.at(1));

    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk) << noticeText(undo).toStdString();
    EXPECT_EQ(handSize(players[0]), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().first()->getId(), bear);
    EXPECT_EQ(libraryIds(players[0]), library);
    EXPECT_EQ(lifeOf(players[0]), life);
    ASSERT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1);
}

/// A late unless whose effect moves the remembered card from the battlefield, when that card only enters as the
/// first link's steps run: the planned battlefield is read, declining moves the card to the graveyard, and undo puts
/// it back in hand with the library.
TEST_F(G6L4Game, ALateUnlessMovingACardNotYetOnTheBattlefieldMovesItAndUndoes)
{
    START_SPELL("Test Flash Zone");
    ASSERT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::UnlessPay);
    const int life = lifeOf(players[0]);
    GameEventStorage declined;
    ASSERT_EQ(answer(1, declined), Response::RespOk) << noticeText(declined).toStdString();
    const PendingResolve *scry = game->getPendingResolve();
    ASSERT_NE(scry, nullptr) << noticeText(declined).toStdString();
    ASSERT_NE(scry->spec.kind, PromptSpec::UnlessPay);
    EXPECT_FALSE(onTable(players[0], bear));
    ASSERT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().first()->getId(), bear);
    EXPECT_EQ(handSize(players[0]), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().first()->getId(), library.at(0));
    EXPECT_EQ(libraryIds(players[0]), library.mid(1));
    EXPECT_EQ(lifeOf(players[0]), life);
    ASSERT_EQ(scry->spec.options.size(), 1) << optionKeys(scry).toStdString();
    EXPECT_TRUE(offers(scry, library.at(1))) << optionKeys(scry).toStdString();
    EXPECT_FALSE(offers(scry, library.at(0))) << "not the card the draw took: " << optionKeys(scry).toStdString();
    GameEventStorage bottomed;
    ASSERT_EQ(answer(0, bottomed), Response::RespOk) << noticeText(bottomed).toStdString();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(libraryIds(players[0]).last(), library.at(1)) << "the scried card went to the bottom";

    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk) << noticeText(undo).toStdString();
    EXPECT_TRUE(zone(players[0], ZoneNames::GRAVE)->getCards().isEmpty());
    EXPECT_FALSE(onTable(players[0], bear));
    EXPECT_EQ(handSize(players[0]), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().first()->getId(), bear);
    EXPECT_EQ(libraryIds(players[0]), library);
    EXPECT_EQ(lifeOf(players[0]), life);
    ASSERT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().first()->getId(), spell->getId());
}

/// A remembered card that is neither on the battlefield nor planned to enter is skipped by an `Origin$ Battlefield`
/// link instead of refusing the resolve: the creature from hand is planned onto the battlefield and exiled, the two
/// remembered cards in exile are left alone by that link, then all three are cloaked. Undo restores hand, library and
/// stack.
TEST_F(G6L4Game, ARememberedCardNeitherOnTheBattlefieldNorEnteringIsSkipped)
{
    startGame();
    fillHand(1);
    Server_Card *spell = put(players[0], QStringLiteral("Test Anonymous"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const QList<int> library = libraryIds(players[0]);
    ASSERT_GE(library.size(), 3);
    Server_Card *bearCard = zone(players[0], ZoneNames::HAND)->getCards().first();
    const int bear = bearCard->getId();
    Server_Card *top1 = zone(players[0], ZoneNames::DECK)->getCard(library.at(0));
    Server_Card *top2 = zone(players[0], ZoneNames::DECK)->getCard(library.at(1));
    ASSERT_NE(top1, nullptr);
    ASSERT_NE(top2, nullptr);
    GameEventStorage resolved;
    ASSERT_EQ(resolve(players[0], spell, resolved), Response::RespOk) << noticeText(resolved).toStdString();
    EXPECT_EQ(game->getPendingResolve(), nullptr) << noticeText(resolved).toStdString();
    EXPECT_TRUE(zone(players[0], ZoneNames::EXILE)->getCards().isEmpty());
    const QList<Server_Card *> table = zone(players[0], ZoneNames::TABLE)->getCards();
    ASSERT_EQ(table.size(), 3);
    for (const Server_Card *card : table) {
        EXPECT_TRUE(card->getFaceDown());
        EXPECT_TRUE(card->isCloaked());
        EXPECT_TRUE(card->getTapped());
    }
    QStringList expectedNames = {bearCard->getName(), top1->getName(), top2->getName()};
    expectedNames.sort();
    QStringList tableNames;
    for (const Server_Card *card : table) {
        tableNames << card->getName();
    }
    tableNames.sort();
    EXPECT_EQ(tableNames, expectedNames) << "the creature from hand and the two skipped exiled cards are all cloaked";
    EXPECT_EQ(handSize(players[0]), 0);
    const QList<int> remaining = libraryIds(players[0]);
    ASSERT_EQ(remaining.size(), library.size() - 2);
    EXPECT_FALSE(remaining.contains(library.at(0)));
    EXPECT_FALSE(remaining.contains(library.at(1)));

    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk) << noticeText(undo).toStdString();
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().isEmpty());
    EXPECT_TRUE(zone(players[0], ZoneNames::EXILE)->getCards().isEmpty());
    EXPECT_EQ(handSize(players[0]), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().first()->getId(), bear);
    EXPECT_EQ(libraryIds(players[0]), library);
    ASSERT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().first()->getId(), spell->getId());
}

/// Paying the cost priced from the remembered card takes the floating mana, skips the effect, and undoes with the rest.
TEST_F(G6L4Game, PayingACostPricedFromTheRememberedCardTakesTheMana)
{
    START_SPELL("Test Scry Flash");
    const int green = ManaTapper::counterIdFor(players[0], QLatin1Char('G'));
    ASSERT_GE(green, 0);
    ASSERT_TRUE(players[0]->getCounters().value(green)->setCount(3));
    GameEventStorage bottomed;
    ASSERT_EQ(answer(0, bottomed), Response::RespOk) << noticeText(bottomed).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::UnlessPay);
    const int life = lifeOf(players[0]);
    GameEventStorage paid;
    ASSERT_EQ(answer(0, paid), Response::RespOk) << noticeText(paid).toStdString();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[0]->getCounters().value(green)->getCount(), 1);
    EXPECT_EQ(lifeOf(players[0]), life) << "paid: the effect does not happen";
    EXPECT_TRUE(onTable(players[0], bear));

    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk) << noticeText(undo).toStdString();
    EXPECT_EQ(players[0]->getCounters().value(green)->getCount(), 3);
    EXPECT_EQ(lifeOf(players[0]), life);
    EXPECT_EQ(libraryIds(players[0]), library);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().first()->getId(), bear);
    ASSERT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1);
}

} // namespace
