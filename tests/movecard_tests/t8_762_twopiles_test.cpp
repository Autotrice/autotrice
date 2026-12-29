/** @file t8_762_twopiles_test.cpp
 *  @brief TwoPiles over two piles an earlier pair of links made (`DefinedPiles$ Remembered,Imprinted`, Abstract
 *         Performance): the parser accepts exactly that form, the chooser picks a pile, each pile goes where its
 *         branch says and the whole resolve undoes as one unit. Scripts are made-up cards.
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
    // Exile the top two face down, then the next two; an opponent chooses a pile. The chosen pile goes to the
    // caster's graveyard, the other one to their hand.
    {"twopiles",
     "Name:Test Two Piles\nManaCost:B\nTypes:Sorcery\nA:SP$ Dig | DigNum$ 2 | ChangeNum$ All | "
     "DestinationZone$ Exile | RememberChanged$ True | ExileFaceDown$ True | SubAbility$ DBDig\n"
     "SVar:DBDig:DB$ Dig | DigNum$ 2 | ChangeNum$ All | DestinationZone$ Exile | Imprint$ True | SubAbility$ DBPiles\n"
     "SVar:DBPiles:DB$ TwoPiles | Zone$ Exile | DefinedPiles$ Remembered,Imprinted | Chooser$ Opponent | "
     "ChosenPile$ ToGrave | UnchosenPile$ DBPlay | SubAbility$ DBCleanup\n"
     "SVar:ToGrave:DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ Graveyard\n"
     "SVar:DBPlay:DB$ Play | Defined$ Remembered | ValidSA$ Spell | WithoutManaCost$ True | Optional$ True | "
     "Amount$ 1 | ForgetPlayed$ True | SubAbility$ DBChangeZone\n"
     "SVar:DBChangeZone:DB$ ChangeZoneAll | ChangeType$ Card.IsRemembered | Origin$ Exile | Destination$ Hand\n"
     "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True | ClearImprinted$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Two Piles", "Test Hidden A", "Test Hidden B", "Test Hidden C", "Test Hidden D"}) {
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

class TwoPilesDefinedTest : public ::testing::Test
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

// The parser reads DefinedPiles$ Remembered,Imprinted; any other pile list stays manual.
rules::FaceSupport supportOf(const char *piles)
{
    return rules::checkSupport(
        rules::CardScript::parse(QString::fromUtf8(kScripts[5][1])
                                     .replace(QStringLiteral("Remembered,Imprinted"), QString::fromLatin1(piles)))
            .faces[0]);
}

QStringList reasonsOf(const char *piles)
{
    const rules::FaceSupport support = supportOf(piles);
    QStringList reasons = support.vetoReasons;
    for (const rules::AbilitySupport &ability : support.abilities) {
        reasons.append(ability.reasons);
    }
    return reasons;
}

TEST(TwoPilesDefinedParserTest, RememberedThenImprintedIsReadAndOtherListsStayManual)
{
    EXPECT_FALSE(reasonsOf("Remembered,Imprinted").contains(QStringLiteral("param:TwoPiles.DefinedPiles")))
        << reasonsOf("Remembered,Imprinted").join(QStringLiteral(", ")).toStdString();
    EXPECT_TRUE(reasonsOf("Imprinted,Remembered,Remembered").contains(QStringLiteral("param:TwoPiles.DefinedPiles")));
    EXPECT_TRUE(reasonsOf("Targeted,Imprinted").contains(QStringLiteral("param:TwoPiles.DefinedPiles")));
}

TEST(TwoPilesDefinedParserTest, ThePileFormIsOnlyReadWhenSomethingImprints)
{
    // No link imprints: the second pile would be an unknown memory, so the card stays manual.
    QString script = QString::fromUtf8(kScripts[5][1]).replace(QStringLiteral(" | Imprint$ True"), QString());
    const rules::FaceSupport support = rules::checkSupport(rules::CardScript::parse(script).faces[0]);
    QStringList reasons = support.vetoReasons;
    for (const rules::AbilitySupport &ability : support.abilities) {
        reasons.append(ability.reasons);
    }
    EXPECT_FALSE(reasons.isEmpty());
}

/// The piles are the cards the first Dig remembered (D, C) and the second Dig imprinted (B, A). The chooser sees
/// the first pile (face down) by its size only and the second by name, and the pile the chooser takes goes to the
/// graveyard while the other one goes to the hand.
TEST_F(TwoPilesDefinedTest, ChooserPicksOneOfTheTwoMadePilesAndEachGoesWhereScripted)
{
    startGame();
    stackLibrary();
    Server_Card *spell = put(players[0], "Test Two Piles", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int hand0 = handSize(players[0]);
    const int grave0 = zone(players[0], ZoneNames::GRAVE)->getCards().size();
    GameEventStorage resolveEvents;
    ASSERT_EQ(resolve(players[0], spell, resolveEvents), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId()) << "the chooser";
    const Event_PromptRequest pickRequest = requestOf(resolveEvents);
    ASSERT_TRUE(pickRequest.has_prompt());
    const QString options = optionLabels(pickRequest).join(QStringLiteral(", "));
    EXPECT_TRUE(options.contains(QStringLiteral("Pile 1: 2 face-down cards"))) << options.toStdString();
    EXPECT_TRUE(options.contains(QStringLiteral("Pile 2: Test Hidden B, Test Hidden A")) ||
                options.contains(QStringLiteral("Pile 2: Test Hidden A, Test Hidden B")))
        << options.toStdString();
    EXPECT_FALSE(options.contains(QStringLiteral("Test Hidden D")));
    EXPECT_FALSE(options.contains(QStringLiteral("Test Hidden C")));

    GameEventStorage pickAnswer;
    ASSERT_EQ(answer(players[1], pickRequest.prompt().prompt_id(), {1}, pickAnswer), Response::RespOk); // pile 2
    // Pile 1 (the face-down first Dig) is the one left: Play asks which of its cards to cast, and the caster casts
    // none.
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(game->getPendingResolve()->responderId, players[0]->getPlayerId()) << "the caster";
    const Event_PromptRequest playRequest = requestOf(pickAnswer);
    ASSERT_TRUE(playRequest.has_prompt());
    EXPECT_EQ(playRequest.prompt().kind(), ServerInfo_Prompt::PICK_CARDS);
    // The caster looks at the face-down pile now: the cast prompt names its cards.
    const QString castable = optionLabels(playRequest).join(QStringLiteral(", "));
    EXPECT_TRUE(castable.contains(QStringLiteral("Test Hidden D"))) << castable.toStdString();
    EXPECT_TRUE(castable.contains(QStringLiteral("Test Hidden C"))) << castable.toStdString();
    GameEventStorage playAnswer;
    ASSERT_EQ(answer(players[0], playRequest.prompt().prompt_id(), {}, playAnswer), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(handSize(players[0]), hand0 + 2) << "the other pile went to the hand";
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), grave0 + 3)
        << "the chosen pile and the spell went to the grave";
    for (Server_Card *card : zone(players[0], ZoneNames::GRAVE)->getCards()) {
        EXPECT_TRUE(card->getName() == QStringLiteral("Test Hidden A") ||
                    card->getName() == QStringLiteral("Test Hidden B") ||
                    card->getName() == QStringLiteral("Test Two Piles"))
            << card->getName().toStdString();
    }
    // The whole resolve (both exiles, the choice, both pile moves) undoes as one unit.
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), hand0);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), grave0);
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 0);
}

TEST_F(TwoPilesDefinedTest, TheOtherPileGoesToTheGraveWhenTheFirstIsChosen)
{
    startGame();
    stackLibrary();
    Server_Card *spell = put(players[0], "Test Two Piles", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int grave0 = zone(players[0], ZoneNames::GRAVE)->getCards().size();
    GameEventStorage resolveEvents;
    ASSERT_EQ(resolve(players[0], spell, resolveEvents), Response::RespOk);
    const Event_PromptRequest pickRequest = requestOf(resolveEvents);
    ASSERT_TRUE(pickRequest.has_prompt());
    GameEventStorage pickAnswer;
    ASSERT_EQ(answer(players[1], pickRequest.prompt().prompt_id(), {0}, pickAnswer), Response::RespOk); // pile 1
    // Pile 2 is the one left: the caster casts none of it, so it all goes to the hand.
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage playAnswer;
    ASSERT_EQ(answer(players[0], requestOf(pickAnswer).prompt().prompt_id(), {}, playAnswer), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), grave0 + 3);
    bool sawD = false;
    for (Server_Card *card : zone(players[0], ZoneNames::GRAVE)->getCards()) {
        sawD = sawD || card->getName() == QStringLiteral("Test Hidden D");
    }
    EXPECT_TRUE(sawD) << "pile 1 is the first Dig's cards, the top of the library";
}

} // namespace
