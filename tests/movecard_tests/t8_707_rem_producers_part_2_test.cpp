/** @file t8_707_rem_producers_part_2_test.cpp
 *  @brief TwoPiles `KeepRemembered$ True` (Hostile Negotiations): the remembered pile survives the first TwoPiles, so a
 *         second one reads the same two piles. The pile the first one picks is turned face up where it lies in exile.
 *         Scripts are made-up cards.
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
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_flip_card.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event.pb.h>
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

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"hiddena", "Name:Test Hidden A\nManaCost:1\nTypes:Creature Bear\nPT:2/2\n"},
    {"hiddenb", "Name:Test Hidden B\nManaCost:1\nTypes:Creature Bear\nPT:2/2\n"},
    {"hiddenc", "Name:Test Hidden C\nManaCost:1\nTypes:Creature Bear\nPT:2/2\n"},
    {"hiddend", "Name:Test Hidden D\nManaCost:1\nTypes:Creature Bear\nPT:2/2\n"},
    // Two face-down piles; the caster turns one face up, then an opponent chooses the pile the caster gets.
    {"negotiations",
     "Name:Test Negotiations\nManaCost:B\nTypes:Instant\nA:SP$ Dig | DigNum$ 2 | ChangeNum$ All | "
     "DestinationZone$ Exile | RememberChanged$ True | ExileFaceDown$ True | SubAbility$ DBDig\n"
     "SVar:DBDig:DB$ Dig | DigNum$ 2 | ChangeNum$ All | DestinationZone$ Exile | Imprint$ True | "
     "ExileFaceDown$ True | SubAbility$ YouChoose\n"
     "SVar:YouChoose:DB$ TwoPiles | Zone$ Exile | DefinedPiles$ Remembered,Imprinted | ChosenPile$ TurnFaceUp | "
     "SubAbility$ TheyChoose | KeepRemembered$ True\n"
     "SVar:TurnFaceUp:DB$ SetState | Defined$ Remembered | Mode$ TurnFaceUp\n"
     "SVar:TheyChoose:DB$ TwoPiles | Zone$ Exile | DefinedPiles$ Remembered,Imprinted | Chooser$ Opponent | "
     "ChosenPile$ ToHand | UnchosenPile$ ToGrave | SubAbility$ DBLoseLife\n"
     "SVar:ToHand:DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ Hand\n"
     "SVar:ToGrave:DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ Graveyard\n"
     "SVar:DBLoseLife:DB$ LoseLife | LifeAmount$ 3 | SubAbility$ DBCleanup\n"
     "SVar:DBCleanup:DB$ Cleanup | ClearImprinted$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Negotiations", "Test Hidden A", "Test Hidden B", "Test Hidden C", "Test Hidden D"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 25; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}
Event_PromptRequest requestOf(const GameEventStorage &ges)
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

/// Everything a non-responder receives, serialized: prompt texts (without options), notes, log lines and moves.
QString othersReceive(const GameEventStorage &ges)
{
    QString text;
    for (const auto *item : ges.getGameEventList()) {
        if (!item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
            continue;
        }
        text += QString::fromStdString(item->getGameEvent().SerializeAsString());
    }
    return text;
}

QStringList optionLabels(const Event_PromptRequest &request)
{
    QStringList labels;
    for (int i = 0; i < request.prompt().options_size(); ++i) {
        labels.append(QString::fromStdString(request.prompt().options(i).label()));
    }
    return labels;
}

QStringList logNotices(const GameEventStorage &ges)
{
    QStringList notices;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (!event.HasExtension(Event_GameLogNotice::ext)) {
            continue;
        }
        const Event_GameLogNotice &notice = event.GetExtension(Event_GameLogNotice::ext);
        notices.append(QString::fromStdString(notice.card_name()) + QStringLiteral(" | ") +
                       QString::fromStdString(notice.reason()));
    }
    return notices;
}

class KeepRememberedPilesTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (int i = 0; i < 2; ++i) {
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
                          .maxPlayers = 2,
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
        for (int i = 0; i < 2; ++i) {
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

    /// Moves the card called @p name (from the hand or the library) to the top of the library.
    static void putOnTop(Server_Player *player, const QString &name)
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            Server_CardZone *z = zone(player, from);
            const QList<Server_Card *> cards = z->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() != name) {
                    continue;
                }
                CardToMove move;
                move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                GameEventStorage ges;
                ASSERT_EQ(player->moveCard(ges, z, {&move}, deck, 0, 0), Response::RespOk);
                return;
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
    }

    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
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

    /// Puts four named cards on top of the caster's library, D on top, then C, B, A.
    void stackLibrary()
    {
        putOnTop(players[0], QStringLiteral("Test Hidden A"));
        putOnTop(players[0], QStringLiteral("Test Hidden B"));
        putOnTop(players[0], QStringLiteral("Test Hidden C"));
        putOnTop(players[0], QStringLiteral("Test Hidden D"));
    }

    static int handSize(Server_Player *player)
    {
        return zone(player, ZoneNames::HAND)->getCards().size();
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

QStringList reasonsOf(const QString &script)
{
    const rules::FaceSupport support = rules::checkSupport(rules::CardScript::parse(script).faces[0]);
    QStringList reasons = support.vetoReasons;
    for (const rules::AbilitySupport &ability : support.abilities) {
        reasons.append(ability.reasons);
    }
    return reasons;
}

TEST(KeepRememberedPilesParserTest, KeepRememberedTrueIsReadAndOtherValuesStayManual)
{
    const QString script = QString::fromUtf8(kScripts[5][1]);
    EXPECT_TRUE(reasonsOf(script).isEmpty()) << reasonsOf(script).join(QStringLiteral(", ")).toStdString();
    QString other = script;
    other.replace(QStringLiteral("KeepRemembered$ True"), QStringLiteral("KeepRemembered$ Maybe"));
    EXPECT_TRUE(reasonsOf(other).contains(QStringLiteral("param:TwoPiles.KeepRemembered")))
        << reasonsOf(other).join(QStringLiteral(", ")).toStdString();
}

/// The ids of the cards a flip event turned face up in exile.
QList<int> turnedUpInExile(const GameEventStorage &ges)
{
    QList<int> ids;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (!event.HasExtension(Event_FlipCard::ext)) {
            continue;
        }
        const Event_FlipCard &flip = event.GetExtension(Event_FlipCard::ext);
        if (flip.zone_name() == ZoneNames::EXILE && !flip.face_down()) {
            ids.append(flip.card_id());
        }
    }
    return ids;
}

class KeepRememberedResolveTest : public KeepRememberedPilesTest
{
protected:
    Event_PromptRequest casterPrompt;
    Event_PromptRequest opponentPrompt;
    GameEventStorage resolveEvents;
    GameEventStorage casterAnswer;
    int hand0 = 0;
    int grave0 = 0;

    /// Casts the card and has the caster turn the second Dig's pile (B, A) face up.
    void chooseSecondPileToTurnUp()
    {
        startGame();
        stackLibrary();
        Server_Card *spell = put(players[0], "Test Negotiations", ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        hand0 = handSize(players[0]);
        grave0 = zone(players[0], ZoneNames::GRAVE)->getCards().size();
        ASSERT_EQ(resolve(players[0], spell, resolveEvents), Response::RespOk);
        ASSERT_NE(game->getPendingResolve(), nullptr);
        ASSERT_EQ(game->getPendingResolve()->responderId, players[0]->getPlayerId()) << "the caster";
        casterPrompt = requestOf(resolveEvents);
        ASSERT_TRUE(casterPrompt.has_prompt());
        ASSERT_EQ(answer(players[0], casterPrompt.prompt().prompt_id(), {1}, casterAnswer), Response::RespOk);
        ASSERT_NE(game->getPendingResolve(), nullptr);
        ASSERT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId()) << "the opponent";
        opponentPrompt = requestOf(casterAnswer);
        ASSERT_TRUE(opponentPrompt.has_prompt());
    }

    QStringList namesIn(const char *name)
    {
        QStringList names;
        for (Server_Card *card : zone(players[0], name)->getCards()) {
            names.append(card->getName());
        }
        return names;
    }
};

TEST_F(KeepRememberedResolveTest, TheCasterSeesBothPilesAndTheOpponentOnlyTheOneTurnedUp)
{
    chooseSecondPileToTurnUp();
    const QString mine = optionLabels(casterPrompt).join(QStringLiteral("; "));
    for (const char *name : {"Test Hidden A", "Test Hidden B", "Test Hidden C", "Test Hidden D"}) {
        EXPECT_TRUE(mine.contains(QLatin1String(name))) << mine.toStdString();
    }
    const QString theirs = optionLabels(opponentPrompt).join(QStringLiteral("; "));
    EXPECT_TRUE(theirs.contains(QStringLiteral("Pile 1: 2 face-down cards"))) << theirs.toStdString();
    EXPECT_TRUE(theirs.contains(QStringLiteral("Test Hidden A"))) << theirs.toStdString();
    EXPECT_TRUE(theirs.contains(QStringLiteral("Test Hidden B"))) << theirs.toStdString();
    EXPECT_FALSE(theirs.contains(QStringLiteral("Test Hidden C"))) << theirs.toStdString();
    EXPECT_FALSE(theirs.contains(QStringLiteral("Test Hidden D"))) << theirs.toStdString();
}

TEST_F(KeepRememberedResolveTest, TheFaceDownPileGoesToHandWithoutBeingShownAndOneUndoTakesAllBack)
{
    chooseSecondPileToTurnUp();
    GameEventStorage last;
    ASSERT_EQ(answer(players[1], opponentPrompt.prompt().prompt_id(), {0}, last), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(turnedUpInExile(last).size(), 2) << "the chosen pile was turned face up in exile";
    EXPECT_TRUE(namesIn(ZoneNames::HAND).contains(QStringLiteral("Test Hidden C")));
    EXPECT_TRUE(namesIn(ZoneNames::HAND).contains(QStringLiteral("Test Hidden D")));
    EXPECT_TRUE(namesIn(ZoneNames::GRAVE).contains(QStringLiteral("Test Hidden A")));
    EXPECT_TRUE(namesIn(ZoneNames::GRAVE).contains(QStringLiteral("Test Hidden B")));
    EXPECT_EQ(players[0]->getLifeTotal(), 37);
    for (const GameEventStorage *events : {&resolveEvents, &casterAnswer, &last}) {
        EXPECT_FALSE(othersReceive(*events).contains(QStringLiteral("Test Hidden C")));
        EXPECT_FALSE(othersReceive(*events).contains(QStringLiteral("Test Hidden D")));
    }
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), hand0);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), grave0);
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 0);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    const auto deck = zone(players[0], ZoneNames::DECK)->getCards();
    ASSERT_GE(deck.size(), 4);
    EXPECT_EQ(deck[0]->getName(), QStringLiteral("Test Hidden D"));
    EXPECT_EQ(deck[3]->getName(), QStringLiteral("Test Hidden A"));
}

TEST_F(KeepRememberedResolveTest, TheTurnedUpPileGoesToHandWhenTheOpponentTakesIt)
{
    chooseSecondPileToTurnUp();
    GameEventStorage last;
    ASSERT_EQ(answer(players[1], opponentPrompt.prompt().prompt_id(), {1}, last), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(namesIn(ZoneNames::HAND).contains(QStringLiteral("Test Hidden A")));
    EXPECT_TRUE(namesIn(ZoneNames::HAND).contains(QStringLiteral("Test Hidden B")));
    EXPECT_TRUE(namesIn(ZoneNames::GRAVE).contains(QStringLiteral("Test Hidden C")));
    EXPECT_TRUE(namesIn(ZoneNames::GRAVE).contains(QStringLiteral("Test Hidden D")));
}

} // namespace
