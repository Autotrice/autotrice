/** @file train_t8_605_conditions_and_amounts_read_after_an_earlier_test.cpp
 *  @brief t8-605: a gated step followed by an ungated step that reads nothing it wrote (Fblthp's shape). Uses
 * made-up scripts only.
 *  @ingroup Tests
 */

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

#include <QList>
#include <QSet>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_shuffle.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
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

/// Picks the lowest candidate, as the server's Fisher-Yates shuffle calls rand(start, i).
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

const char *kFblthp =
    "Name:Test Fblthp\nManaCost:1 U\nTypes:Creature Homunculus\nPT:1/1\n"
    "A:AB$ Draw | Cost$ 0 | NumCards$ 2 | SubAbility$ DBWin\n"
    "SVar:DBWin:DB$ WinsGame | Defined$ You | ConditionCheckSVar$ X | ConditionSVarCompare$ EQ0 | SubAbility$ DBMove\n"
    "SVar:DBMove:DB$ ChangeZone | Origin$ Battlefield | Destination$ Library | Shuffle$ True | Defined$ Self\n"
    "SVar:X:Count$ValidLibrary Card.YouOwn\n";

// Breena, the Demagogue: the trigger fires for an attacked opponent with more life than the lowest opponent.
const char *kBreena =
    "Name:Test Breena\nManaCost:1 W B\nTypes:Legendary Creature Bird Warlock\nPT:1/3\n"
    "T:Mode$ AttackersDeclaredOneTarget | AttackedTarget$ Opponent.lifeGTX | Execute$ TrigDraw | TriggerZones$ "
    "Battlefield\n"
    "SVar:TrigDraw:DB$ Draw | Defined$ TriggeredAttackingPlayer | SubAbility$ DBPutCounter | ConditionCheckSVar$ "
    "PlayerCountDefinedTriggeredAttackedTarget$HasPropertylifeGTX\n"
    "SVar:DBPutCounter:DB$ PutCounter | Choices$ Creature.YouCtrl | CounterType$ P1P1 | CounterNum$ 2 | "
    "ConditionCheckSVar$ PlayerCountDefinedTriggeredAttackedTarget$HasPropertylifeGTX\n"
    "SVar:X:PlayerCountOpponents$LowestLifeTotal\n";

const char *kScripts[][2] = {
    {"breena", kBreena},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ GainLife | LifeAmount$ 1\n"},
    {"fblthp", kFblthp},
};

class T8605AfterEarlierTest : public ::testing::Test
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

    static std::string makeDeck()
    {
        DeckList deck;
        for (int i = 0; i < 4; ++i) {
            deck.addCard("Test Fblthp", "main");
        }
        for (int i = 0; i < 6; ++i) {
            deck.addCard("Test Bolt", "main");
        }
        deck.addCard("Test Breena", "main");
        for (int i = 0; i < 29; ++i) {
            deck.addCard("Test Bear", "main");
        }
        return deck.writeToString_Native().toStdString();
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

    Server_Card *activate(Server_Card *card)
    {
        Command_ActivateAbility activate;
        activate.set_card_id(card->getId());
        activate.set_ability_index(0);
        activate.set_pay_cost(false);
        ResponseContainer rc(0);
        GameEventStorage ges;
        if (players[0]->cmdActivateAbility(activate, rc, ges) != Response::RespOk) {
            return nullptr;
        }
        return zone(players[0], ZoneNames::STACK)->getCards().last();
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

    /// Moves cards from the top of the library to the graveyard until @p keep remain.
    void trimLibrary(Server_Player *player, int keep)
    {
        while (zone(player, ZoneNames::DECK)->getCards().size() > keep) {
            CardToMove move;
            move.set_card_id(0);
            GameEventStorage ges;
            ASSERT_EQ(
                player->moveCard(ges, zone(player, ZoneNames::DECK), {&move}, zone(player, ZoneNames::GRAVE), 0, 0),
                Response::RespOk);
        }
    }

    static QString refusal(const GameEventStorage &ges)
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
};

} // namespace

TEST_F(T8605AfterEarlierTest, FblthpShapeIsSupported)
{
    const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(QString::fromLatin1(kFblthp)).faces[0]);
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].supported);
}

// A library that still holds cards after the draw: no win, and the tail still moves the source into the library.
TEST_F(T8605AfterEarlierTest, CardsLeftNoWinAndTheSourceShufflesIn)
{
    startGame();
    Server_Card *source = put(players[0], "Test Fblthp");
    ASSERT_NE(source, nullptr);
    const int libBefore = zone(players[0], ZoneNames::DECK)->getCards().size();
    Server_Card *spell = activate(source);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusal(ges).toStdString();
    EXPECT_FALSE(players[0]->getConceded());
    EXPECT_FALSE(players[1]->getConceded());
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), libBefore - 2 + 1);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCard(source->getId()), nullptr);
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), libBefore);
    EXPECT_NE(zone(players[0], ZoneNames::TABLE)->getCard(source->getId()), nullptr);
}

// The draw empties the library: the win asks each opponent to concede (they decline here), and the tail still runs.
TEST_F(T8605AfterEarlierTest, EmptyLibraryOffersTheWinAndTheSourceStillShufflesIn)
{
    startGame();
    Server_Card *source = put(players[0], "Test Fblthp");
    ASSERT_NE(source, nullptr);
    trimLibrary(players[0], 2);
    Server_Card *spell = activate(source);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusal(ges).toStdString();
    for (int opponent = 1; opponent <= 2; ++opponent) {
        const PendingResolve *pending = game->getPendingResolve();
        ASSERT_NE(pending, nullptr) << "opponent " << opponent;
        EXPECT_EQ(pending->responderId, players[opponent]->getPlayerId());
        GameEventStorage answered;
        ASSERT_EQ(answer(players[opponent], pending->promptId, {1}, answered), Response::RespOk);
    }
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCard(source->getId()), nullptr);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), 1);
}

// ---- t8-947: Breena's AttackedTarget$ Opponent.lifeGTX and the life condition read from the trigger event ----

namespace
{
bool allSupported(const rules::FaceSupport &s, QString *why = nullptr)
{
    bool ok = !s.abilities.isEmpty();
    for (const auto &a : s.abilities) {
        ok = ok && a.supported;
        if (why && !a.supported) {
            *why += a.source + " " + a.reasons.join(", ") + "; ";
        }
    }
    return ok;
}
} // namespace

TEST_F(T8605AfterEarlierTest, BreenaShapeIsSupported)
{
    QString why;
    EXPECT_TRUE(
        allSupported(rules::checkSupport(rules::CardScript::parse(QString::fromLatin1(kBreena)).faces[0]), &why))
        << why.toStdString();
}

TEST_F(T8605AfterEarlierTest, BreenaWithoutTheLowestLifeSVarStaysRefused)
{
    QString text = QString::fromLatin1(kBreena);
    text.remove(QStringLiteral("SVar:X:PlayerCountOpponents$LowestLifeTotal\n"));
    EXPECT_FALSE(allSupported(rules::checkSupport(rules::CardScript::parse(text).faces[0])));
}

class T8947BreenaTest : public T8605AfterEarlierTest
{
protected:
    Response::ResponseCode declare(Server_Player *player, const Server_Card *card, int defender)
    {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_defender_player_id(defender);
        cmd.set_defender_card_id(-1);
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdDeclareAttacker(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode confirmAttackers(Server_Player *player)
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(Command_ConfirmCombat::ATTACKERS);
        cmd.set_unconfirm(false);
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdConfirmCombat(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    static QList<Server_Card *> offers(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                result.append(card);
            }
        }
        return result;
    }

    static void setLife(Server_Player *player, int life)
    {
        ASSERT_TRUE(player->getCounters().value(0)->setCount(life));
    }

    static int counters(const Server_Card *card)
    {
        return card->getCounter(card->counterIdForType(QStringLiteral("P1P1")));
    }

    /// Player @p attackerIndex attacks player @p defenderIndex with a bear; A holds Breena and a bear.
    /// Returns the offers A has after the declaration.
    QList<Server_Card *> attack(int attackerIndex, int defenderIndex, Server_Card *&attackerBear)
    {
        game->setActivePlayer(players[attackerIndex]->getPlayerId());
        game->setActivePhase(5);
        attackerBear = put(players[attackerIndex], "Test Bear");
        if (!attackerBear) {
            return {};
        }
        attackerBear->setPT("2/2");
        EXPECT_EQ(declare(players[attackerIndex], attackerBear, players[defenderIndex]->getPlayerId()),
                  Response::RespOk);
        EXPECT_EQ(confirmAttackers(players[attackerIndex]), Response::RespOk);
        return offers(players[0]);
    }
};

// B (20) attacks C (10, the lowest): C does not have more life than another opponent, so nothing happens.
TEST_F(T8947BreenaTest, AttackingTheLowestLifeOpponentDoesNothing)
{
    startGame();
    put(players[0], "Test Breena");
    setLife(players[1], 20);
    setLife(players[2], 10);
    Server_Card *bear = nullptr;
    EXPECT_TRUE(attack(1, 2, bear).isEmpty());
}

// C (10) attacks B (20, more than the lowest): C draws a card and A puts two +1/+1 counters on a creature.
TEST_F(T8947BreenaTest, AttackingAHigherLifeOpponentDrawsAndPutsCounters)
{
    startGame();
    Server_Card *breena = put(players[0], "Test Breena");
    ASSERT_NE(breena, nullptr);
    breena->setPT("1/3");
    setLife(players[1], 20);
    setLife(players[2], 10);
    Server_Card *bear = nullptr;
    const QList<Server_Card *> found = attack(2, 1, bear);
    ASSERT_EQ(found.size(), 1) << "offers for A";
    const int handBefore = zone(players[2], ZoneNames::HAND)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], found.first(), ges), Response::RespOk) << refusal(ges).toStdString();
    if (const PendingResolve *pending = game->getPendingResolve()) {
        GameEventStorage answered;
        ASSERT_EQ(answer(players[0], pending->promptId, {0}, answered), Response::RespOk);
    }
    EXPECT_EQ(zone(players[2], ZoneNames::HAND)->getCards().size(), handBefore + 1);
    EXPECT_EQ(counters(breena) + counters(bear), 2) << "two counters on one creature";
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(zone(players[2], ZoneNames::HAND)->getCards().size(), handBefore);
    EXPECT_EQ(counters(breena) + counters(bear), 0);
}

// Equal life totals: nobody has more life than another opponent, so nothing happens.
TEST_F(T8947BreenaTest, EqualLifeTotalsDoNothing)
{
    startGame();
    put(players[0], "Test Breena");
    setLife(players[1], 15);
    setLife(players[2], 15);
    Server_Card *bear = nullptr;
    EXPECT_TRUE(attack(2, 1, bear).isEmpty());
}
