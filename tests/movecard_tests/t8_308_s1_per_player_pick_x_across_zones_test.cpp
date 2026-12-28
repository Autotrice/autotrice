/** @file t8_308_s1_per_player_pick_x_across_zones_test.cpp
 *  @brief t8-308 s1: each acting player picks X cards of their own across the battlefield, hand and graveyard and
 *         exiles them together (Descent into Madness, Lich's Mastery). Real Forge scripts are read from
 *         FORGE_CARDSFOLDER.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_gap_recorder.h"
#include "game/server_move_card_struct.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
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
#include <libcockatrice/protocol/pb/commands.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// The server code links against one shared RNG handle (the deck is shuffled when the game starts).
RNG_Abstract *rng = nullptr;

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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"squire", "Name:Test Squire\nManaCost:W\nTypes:Creature Human\nPT:1/1\n"},
    {"giant", "Name:Test Giant\nManaCost:5 R\nTypes:Creature Giant\nPT:6/6\n"},
    {"own_pick", "Name:Test Own Pick\nManaCost:B\nTypes:Sorcery\nA:SP$ ChangeZone | "
                 "Origin$ Battlefield,Hand,Graveyard | Destination$ Exile | ChangeType$ Card.YouCtrl | "
                 "ChangeNum$ 2 | Mandatory$ True\n"},
    {"despair", "Name:Test Despair\nManaCost:B\nTypes:Enchantment\nA:AB$ PutCounter | Cost$ 0 | Defined$ Self | "
                "CounterType$ DESPAIR | CounterNum$ 1 | SubAbility$ DBExile\n"
                "SVar:DBExile:DB$ ChangeZone | DefinedPlayer$ Player | ChangeNum$ X | Hidden$ True | "
                "Origin$ Battlefield,Hand | Destination$ Exile | Mandatory$ True\n"
                "SVar:X:Count$CardCounters.DESPAIR\n"},
    {"each_pick", "Name:Test Each Pick\nManaCost:B\nTypes:Sorcery\nA:SP$ ChangeZone | DefinedPlayer$ Player | "
                  "Hidden$ True | Origin$ Battlefield,Hand | Destination$ Exile | ChangeNum$ X | "
                  "Mandatory$ True\nSVar:X:Number$1\n"},
};

QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

QStringList faceReasons(const QString &script)
{
    const rules::FaceSupport support = rules::checkSupport(rules::CardScript::parse(script).faces[0]);
    QStringList reasons = support.vetoReasons;
    for (const rules::AbilitySupport &ability : support.abilities) {
        reasons.append(ability.reasons);
    }
    return reasons;
}

QStringList linkReasons(const QString &line)
{
    const QMap<QString, QString> svars{{"X", "Number$2"}};
    return rules::checkAbilityLink(rules::ScriptAbility::parse(line), false, &svars);
}

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Own Pick", "Test Each Pick", "Test Despair", "Test Squire", "Test Giant"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8308S1Test : public ::testing::Test
{
protected:
    LowestRng testRng;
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

    void startGame()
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
                          .commanderRules = true,
                          .automateCardEffects = true};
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

    /// Moves the first card called @p name from hand or library to @p to and returns it.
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

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static int count(Server_Player *player, const char *zoneName, const QString &cardName = {})
    {
        int n = 0;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            n += cardName.isEmpty() || card->getName() == cardName ? 1 : 0;
        }
        return n;
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

QString notices(const GameEventStorage &ges)
{
    QStringList out;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext)) {
            const Event_GameLogNotice &notice = event.GetExtension(Event_GameLogNotice::ext);
            out.append(QStringLiteral("%1: %2 %3")
                           .arg(notice.notice_type())
                           .arg(QString::fromStdString(notice.card_name()))
                           .arg(QString::fromStdString(notice.reason())));
        }
    }
    return out.join(QStringLiteral("\n"));
}

QString gaps(const Server_Game *game)
{
    QStringList out;
    for (const gaplog::GapRecord &record : game->gapRecorder().snapshot().gaps) {
        out.append(record.code + QStringLiteral(": ") + record.detail);
    }
    return out.join(QStringLiteral("\n"));
}

const QString kPickLine = QStringLiteral("DB$ ChangeZone | Origin$ Battlefield,Hand,Graveyard | Destination$ Exile | "
                                         "ChangeType$ Card.YouCtrl | ChangeNum$ X | Mandatory$ True");

TEST(T8308S1Support, MandatoryPickAcrossBattlefieldHandGraveyardToExileIsRead)
{
    EXPECT_EQ(linkReasons(kPickLine), QStringList());
    EXPECT_EQ(linkReasons(QStringLiteral("DB$ ChangeZone | DefinedPlayer$ Player | Hidden$ True | "
                                         "Origin$ Battlefield,Hand | Destination$ Exile | ChangeNum$ X | "
                                         "Mandatory$ True")),
              QStringList());
    QString swapped = kPickLine;
    swapped.replace("Battlefield,Hand,Graveyard", "Graveyard,Hand,Battlefield");
    EXPECT_EQ(linkReasons(swapped), QStringList());
}

TEST(T8308S1Support, OtherShapesStayManual)
{
    for (const char *destination : {"Hand", "Graveyard", "Library", "Battlefield"}) {
        QString line = kPickLine;
        line.replace("Exile", destination);
        EXPECT_FALSE(linkReasons(line).isEmpty()) << destination;
    }
    for (const char *extra : {" | AtRandom$ True", " | Chooser$ Opponent", " | DefinedPlayer$ TriggeredPlayer",
                              " | Tapped$ True", " | Shuffle$ True", " | Hidden$ False", " | RememberChanged$ True"}) {
        EXPECT_FALSE(linkReasons(kPickLine + extra).isEmpty()) << extra;
    }
    // review-G1: every opponent acting is read since t8-942 (Nicol Bolas, Dragon-God); see
    // zone_opponent_word_gate_test.
    EXPECT_EQ(linkReasons(kPickLine + QStringLiteral(" | DefinedPlayer$ Opponent")), QStringList());
    QString optional = kPickLine;
    optional.replace(" | Mandatory$ True", "");
    EXPECT_FALSE(linkReasons(optional).isEmpty());
    QString withLibrary = kPickLine;
    withLibrary.replace("Battlefield,Hand,Graveyard", "Battlefield,Hand,Library");
    EXPECT_FALSE(linkReasons(withLibrary).isEmpty());
}

TEST(T8308S1Support, RealDescentIntoMadnessAndLichsMasteryAreRead)
{
    for (const char *file : {"d/descent_into_madness.txt", "l/lichs_mastery.txt"}) {
        const QString script = realScript(QString::fromLatin1(file));
        if (script.isEmpty()) {
            GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
        }
        EXPECT_EQ(faceReasons(script), QStringList()) << file;
    }
}

class T8308S1Pick : public T8308S1Test
{
protected:
    Server_Card *bear = nullptr;

    static void emptyHand(Server_Player *player)
    {
        while (!zone(player, ZoneNames::HAND)->getCards().isEmpty()) {
            CardToMove back;
            back.set_card_id(zone(player, ZoneNames::HAND)->getCards().first()->getId());
            GameEventStorage ges;
            ASSERT_EQ(
                player->moveCard(ges, zone(player, ZoneNames::HAND), {&back}, zone(player, ZoneNames::DECK), -1, 0),
                Response::RespOk);
        }
    }

    /// Player 0: a squire and a giant in hand and a bear on the battlefield. Player 1: a bear on the battlefield only.
    void deal()
    {
        startGame();
        emptyHand(players[0]);
        emptyHand(players[1]);
        put(players[0], "Test Squire", ZoneNames::HAND);
        put(players[0], "Test Giant", ZoneNames::HAND);
        bear = put(players[0], "Test Bear", ZoneNames::TABLE);
        ASSERT_NE(bear, nullptr);
        ASSERT_NE(put(players[1], "Test Bear", ZoneNames::TABLE), nullptr);
    }

    void cast(const QString &name)
    {
        Server_Card *spell = put(players[0], name, ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << notices(ges).toStdString();
    }

    /// Answers the pending question with the options carrying @p labels.
    void pickLabels(const QStringList &labels, int expectedOptions)
    {
        ASSERT_NE(game->getPendingResolve(), nullptr) << gaps(game).toStdString();
        const auto &options = game->getPendingResolve()->spec.options;
        EXPECT_EQ(options.size(), expectedOptions);
        Command_PromptResponse pick;
        pick.set_prompt_id(game->getPendingResolve()->promptId);
        QStringList left = labels;
        for (int i = 0; i < options.size(); ++i) {
            if (left.contains(options[i].label)) {
                left.removeOne(options[i].label);
                pick.add_option(i);
            }
        }
        EXPECT_TRUE(left.isEmpty());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdPromptResponse(pick, rc, ges), Response::RespOk);
    }
};

TEST_F(T8308S1Pick, CasterPicksTwoAcrossBattlefieldAndHandAndUndoPutsThemBack)
{
    deal();
    cast("Test Own Pick");
    pickLabels({"Test Bear", "Test Squire"}, 3);
    EXPECT_EQ(count(players[0], ZoneNames::EXILE), 2) << gaps(game).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(count(players[0], ZoneNames::HAND, "Test Squire"), 0);
    EXPECT_EQ(count(players[0], ZoneNames::HAND, "Test Giant"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1); // another player's permanent is never offered
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::EXILE), 0);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::HAND, "Test Squire"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::HAND, "Test Giant"), 1);
}

TEST_F(T8308S1Pick, EachPlayerExilesOneOfTheirOwnAndUndoRestoresBoth)
{
    deal();
    cast("Test Each Pick");
    // Player 0 has three cards to choose from; player 1's only one is forced.
    pickLabels({"Test Giant"}, 3);
    EXPECT_EQ(count(players[0], ZoneNames::EXILE, "Test Giant"), 1) << gaps(game).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Bear"), 1);
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::EXILE), 0);
    EXPECT_EQ(count(players[0], ZoneNames::HAND, "Test Giant"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE), 0);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
}

int counterTotal(const Server_Card *card)
{
    int total = 0;
    for (int value : card->getCounters()) {
        total += value;
    }
    return total;
}

TEST_F(T8308S1Pick, CounterAmountXIsReadAfterThePlannedCounterAndUndoRestoresAll)
{
    deal();
    Server_Card *despair = put(players[0], "Test Despair", ZoneNames::TABLE);
    ASSERT_NE(despair, nullptr);
    Command_ActivateAbility cmd;
    cmd.set_card_id(despair->getId());
    cmd.set_ability_index(0);
    cmd.set_pay_cost(false);
    ResponseContainer rc(0);
    GameEventStorage act;
    ASSERT_EQ(players[0]->cmdActivateAbility(cmd, rc, act), Response::RespOk);
    Server_Card *ability = zone(players[0], ZoneNames::STACK)->getCards().last();
    ASSERT_NE(ability, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], ability, ges), Response::RespOk) << notices(ges).toStdString();
    // One counter makes X = 1: player 0 picks among the bear, the enchantment and two hand cards.
    pickLabels({"Test Giant"}, 4);
    EXPECT_EQ(counterTotal(despair), 1) << gaps(game).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::EXILE, "Test Giant"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Bear"), 1);
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::EXILE), 0);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE), 0);
    EXPECT_EQ(count(players[0], ZoneNames::HAND, "Test Giant"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(counterTotal(despair), 0);
}

} // namespace
