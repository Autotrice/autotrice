/** @file t8_476_piles_with_a_hidden_pile_test.cpp
 *  @brief TwoPiles with a hidden pile: FaceDown$ One / True keep the hidden pile's card names and ids out of the
 *         chooser's prompt, the public note and the moves that follow. Scripts are made-up cards.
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
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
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
    // Three distinguishable library cards, so a hidden pile's names can be looked for in what players receive.
    {"hiddena", "Name:Test Hidden A\nManaCost:1\nTypes:Creature Bear\nPT:2/2\n"},
    {"hiddenb", "Name:Test Hidden B\nManaCost:1\nTypes:Creature Bear\nPT:2/2\n"},
    {"hiddenc", "Name:Test Hidden C\nManaCost:1\nTypes:Creature Bear\nPT:2/2\n"},
    // The caster looks at the top three cards; the caster separates them; an opponent chooses a pile. Pile 1 is the
    // picked cards and goes to the caster's hand, pile 2 goes to the graveyard.
    {"pilesone",
     "Name:Test Hidden Piles One\nManaCost:B\nTypes:Sorcery\nA:SP$ PeekAndReveal | Defined$ You | PeekAmount$ 3 | "
     "NoPeek$ True | NoReveal$ True | RememberPeeked$ True | SubAbility$ DBPiles\n"
     "SVar:DBPiles:DB$ TwoPiles | Defined$ You | DefinedCards$ Remembered | Separator$ You | Chooser$ Opponent | "
     "FaceDown$ One | ChosenPile$ DBHand | UnchosenPile$ DBGrave | Zone$ Library\n"
     "SVar:DBHand:DB$ ChangeZone | Defined$ Remembered | Origin$ Library | Destination$ Hand\n"
     "SVar:DBGrave:DB$ ChangeZone | Defined$ Remembered | Origin$ Library | Destination$ Graveyard\n"},
    {"pilestrue",
     "Name:Test Hidden Piles True\nManaCost:B\nTypes:Sorcery\nA:SP$ PeekAndReveal | Defined$ You | PeekAmount$ 3 | "
     "NoPeek$ True | NoReveal$ True | RememberPeeked$ True | SubAbility$ DBPiles\n"
     "SVar:DBPiles:DB$ TwoPiles | Defined$ You | DefinedCards$ Remembered | Separator$ You | Chooser$ Opponent | "
     "FaceDown$ True | ChosenPile$ DBHand | UnchosenPile$ DBGrave | Zone$ Library\n"
     "SVar:DBHand:DB$ ChangeZone | Defined$ Remembered | Origin$ Library | Destination$ Hand\n"
     "SVar:DBGrave:DB$ ChangeZone | Defined$ Remembered | Origin$ Library | Destination$ Graveyard\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Hidden Piles One", "Test Hidden Piles True", "Test Hidden A", "Test Hidden B", "Test Hidden C"}) {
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

class HiddenPilesTest : public ::testing::Test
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

    /// Puts the three named cards on top of the caster's library, C on top, then B, then A.
    void stackLibrary()
    {
        putOnTop(players[0], QStringLiteral("Test Hidden A"));
        putOnTop(players[0], QStringLiteral("Test Hidden B"));
        putOnTop(players[0], QStringLiteral("Test Hidden C"));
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

/// Resolves the spell, answers the separator's split with @p picked cards (indices into the peeked pile) and returns
/// the prompt the chooser got. The chooser has not answered yet.
TEST_F(HiddenPilesTest, ChooserOnlySeesTheHiddenPilesCountInThePromptAndTheNote)
{
    startGame();
    stackLibrary();
    Server_Card *spell = put(players[0], "Test Hidden Piles One", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int hand0 = handSize(players[0]);
    GameEventStorage resolveEvents;
    ASSERT_EQ(resolve(players[0], spell, resolveEvents), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(game->getPendingResolve()->responderId, players[0]->getPlayerId()) << "the separator";
    const Event_PromptRequest splitRequest = requestOf(resolveEvents);
    ASSERT_TRUE(splitRequest.has_prompt());
    EXPECT_NE(QString::fromStdString(splitRequest.prompt().text()).indexOf(QStringLiteral("face down")), -1)
        << "the separator is told which pile will be face down";
    EXPECT_TRUE(optionLabels(splitRequest).join(QStringLiteral(", ")).contains(QStringLiteral("Test Hidden C")))
        << "the separator may see the cards";

    GameEventStorage splitAnswer;
    ASSERT_EQ(answer(players[0], splitRequest.prompt().prompt_id(), {0}, splitAnswer), Response::RespOk); // pile 1 = C
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId()) << "the chooser";
    const Event_PromptRequest pickRequest = requestOf(splitAnswer);
    ASSERT_TRUE(pickRequest.has_prompt());
    const QString pickText = QString::fromStdString(pickRequest.prompt().text());
    const QString pickOptions = optionLabels(pickRequest).join(QStringLiteral(", "));
    EXPECT_FALSE(pickText.contains(QStringLiteral("Test Hidden C")));
    EXPECT_FALSE(pickOptions.contains(QStringLiteral("Test Hidden C"))) << "the hidden pile is named by its count";
    EXPECT_TRUE(pickOptions.contains(QStringLiteral("face-down card"))) << pickOptions.toStdString();
    EXPECT_TRUE(pickOptions.contains(QStringLiteral("Test Hidden A"))) << "the face-up pile keeps its names";
    EXPECT_TRUE(pickOptions.contains(QStringLiteral("Test Hidden B")));
    // The chooser is the only player the prompt names cards to; everyone else gets the text without options.
    EXPECT_FALSE(othersReceive(splitAnswer).contains(QStringLiteral("Test Hidden C")));

    GameEventStorage pickAnswer;
    ASSERT_EQ(answer(players[1], pickRequest.prompt().prompt_id(), {0}, pickAnswer), Response::RespOk); // hidden pile
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    const QString notices = logNotices(pickAnswer).join(QStringLiteral("\n"));
    EXPECT_TRUE(notices.contains(QStringLiteral("face-down card"))) << notices.toStdString();
    EXPECT_FALSE(notices.contains(QStringLiteral("Test Hidden C"))) << "the public note hides the pile";
    EXPECT_FALSE(othersReceive(pickAnswer).contains(QStringLiteral("Test Hidden C")))
        << "no prompt, note, log or move sent to the others names the hidden pile";
    EXPECT_EQ(handSize(players[0]), hand0 + 1) << "the hidden pile went to the caster's hand";
    // The whole resolve (split, choice, both pile moves) undoes as one unit.
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), hand0);
}

TEST_F(HiddenPilesTest, FaceDownTrueHidesBothPiles)
{
    startGame();
    stackLibrary();
    Server_Card *spell = put(players[0], "Test Hidden Piles True", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage resolveEvents;
    ASSERT_EQ(resolve(players[0], spell, resolveEvents), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    const Event_PromptRequest splitRequest = requestOf(resolveEvents);
    ASSERT_TRUE(splitRequest.has_prompt());
    GameEventStorage splitAnswer;
    ASSERT_EQ(answer(players[0], splitRequest.prompt().prompt_id(), {0}, splitAnswer), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    const QString options = optionLabels(requestOf(splitAnswer)).join(QStringLiteral(", "));
    for (const char *name : {"Test Hidden A", "Test Hidden B", "Test Hidden C"}) {
        EXPECT_FALSE(options.contains(QString::fromLatin1(name))) << name << ": " << options.toStdString();
    }
    EXPECT_TRUE(options.contains(QStringLiteral("2 face-down cards"))) << options.toStdString();
    EXPECT_TRUE(options.contains(QStringLiteral("1 face-down card"))) << options.toStdString();
}

TEST_F(HiddenPilesTest, AnEmptyHiddenPileIsLegal)
{
    startGame();
    stackLibrary();
    Server_Card *spell = put(players[0], "Test Hidden Piles One", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage resolveEvents;
    ASSERT_EQ(resolve(players[0], spell, resolveEvents), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    const Event_PromptRequest splitRequest = requestOf(resolveEvents);
    ASSERT_TRUE(splitRequest.has_prompt());
    GameEventStorage splitAnswer;
    ASSERT_EQ(answer(players[0], splitRequest.prompt().prompt_id(), {}, splitAnswer), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    const Event_PromptRequest pickRequest = requestOf(splitAnswer);
    const QString options = optionLabels(pickRequest).join(QStringLiteral(", "));
    EXPECT_TRUE(options.contains(QStringLiteral("Pile 1: 0 face-down cards"))) << options.toStdString();
    EXPECT_TRUE(options.contains(QStringLiteral("Pile 2: Test Hidden C, Test Hidden B, Test Hidden A")))
        << options.toStdString();
    GameEventStorage pickAnswer;
    ASSERT_EQ(answer(players[1], pickRequest.prompt().prompt_id(), {0}, pickAnswer), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(logNotices(pickAnswer).join(QStringLiteral("\n")).contains(QStringLiteral("0 face-down cards")));
}

} // namespace
