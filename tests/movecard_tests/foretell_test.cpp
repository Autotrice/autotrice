/** @file foretell_test.cpp
 *  @brief Tests for Foretell (KW-FORETELL): a card with `K:Foretell` put face down into exile from its owner's hand is
 *         foretold; cast from exile on a later turn it is priced with its foretell cost. Scripts are made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_support.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_capabilities.h"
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
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/event_set_counter.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_card_support.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/response_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/alt_cast_spec.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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
    bool hasLibrary = true;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return hasLibrary ? &library : nullptr;
    }
};

const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"mountain", "Name:Mountain\nTypes:Basic Land Mountain\n"},
    {"foreteller", "Name:Test Foreteller\nManaCost:2 R R\nTypes:Instant\nK:Foretell:R\nA:SP$ GainLife | Cost$ 2 R R | "
                   "Defined$ You | LifeAmount$ 2\n"},
    {"plainspell",
     "Name:Test Plain Spell\nManaCost:R\nTypes:Instant\nA:SP$ GainLife | Cost$ R | Defined$ You | LifeAmount$ 2\n"},
    // Cosmos Charger-like: foretelling may be done on any turn and costs {1} less.
    {"charger", "Name:Test Charger\nManaCost:1 U\nTypes:Creature Horror\nPT:2/2\n"
                "S:Mode$ ForetellAnyTurn | ValidPlayer$ You\n"
                "S:Mode$ ReduceCost | ValidSpell$ Static.Foretelling | Activator$ You | Amount$ 1\n"},
    // A link gated on the foretell cast flag: the first gain always, the second only when the spell was foretold.
    {"gated", "Name:Test Gated Foreteller\nManaCost:1 R\nTypes:Instant\nK:Foretell:R\n"
              "A:SP$ GainLife | Cost$ 1 R | Defined$ You | LifeAmount$ 2 | SubAbility$ DBForetold\n"
              "SVar:DBForetold:DB$ GainLife | Defined$ You | LifeAmount$ 3 | Condition$ Foretold\n"},
    // One of two effects, by whether the spell was foretold.
    {"forked", "Name:Test Forked Foreteller\nManaCost:1 R\nTypes:Instant\nK:Foretell:R\n"
               "A:SP$ Branch | Cost$ 1 R | BranchConditionSVar$ X | TrueSubAbility$ DBMore | FalseSubAbility$ DBLess\n"
               "SVar:DBMore:DB$ GainLife | Defined$ You | LifeAmount$ 5\n"
               "SVar:DBLess:DB$ GainLife | Defined$ You | LifeAmount$ 2\nSVar:X:Count$Foretold.1.0\n"},
    // Twincast-like: copies the targeted instant.
    {"twin", "Name:Test Twin\nManaCost:U\nTypes:Instant\n"
             "A:SP$ CopySpellAbility | ValidTgts$ Instant | TargetType$ Spell | MayChooseTarget$ True\n"},
    // Helm of Awakening: "spells cost {1} less", a spell cost with no ValidSpell.
    {"helm", "Name:Test Helm\nManaCost:2\nTypes:Artifact\n"
             "S:Mode$ ReduceCost | ValidCard$ Card | Type$ Spell | Amount$ 1\n"},
};

/// The real script of @p file ("s/saw_it_coming.txt") from FORGE_CARDSFOLDER, or an empty string.
QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

const char *kRealScripts[][2] = {
    {"s/saw_it_coming.txt", "saw it coming"},
    {"d/doomskar.txt", "doomskar"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Foreteller", "Test Plain Spell", "Saw It Coming", "Doomskar", "Test Charger",
                             "Test Gated Foreteller", "Test Forked Foreteller", "Test Twin", "Test Helm"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Mountain", "main");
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

class ActivateAbilityTest : public ::testing::Test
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
        for (const auto &[file, key] : kRealScripts) {
            const QString text = realScript(file);
            if (!text.isEmpty()) {
                server.library.addScript(key, text);
            }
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

    /// Moves the first card called @p name from hand or library to the battlefield and returns it.
    static Server_Card *put(Server_Player *player, const QString &name)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, ZoneNames::TABLE)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, ZoneNames::TABLE), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, ZoneNames::TABLE)->getCards()) {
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

    static int pool(Server_Player *player, const QString &counterName)
    {
        for (const Server_Counter *c : player->getCounters()) {
            if (c->getName() == counterName) {
                return c->getCount();
            }
        }
        return -1;
    }

    static int totalPool(Server_Player *player)
    {
        int n = 0;
        for (const char *name : {"w", "u", "b", "r", "g", "x"}) {
            n += pool(player, QString::fromLatin1(name));
        }
        return n;
    }

    struct Tapped
    {
        Response::ResponseCode code;
        Response_TapForMana response;
        bool hasResponse = false;
    };

    static Tapped tap(Server_Player *player,
                      const Server_Card *card,
                      GameEventStorage &ges,
                      int ability = 0,
                      const QStringList &choice = {})
    {
        Command_TapForMana cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        cmd.set_ability_index(ability);
        for (const QString &c : choice) {
            cmd.add_choice(c.toStdString());
        }
        ResponseContainer rc(0);
        Tapped result;
        result.code = player->cmdTapForMana(cmd, rc, ges);
        if (auto *re = dynamic_cast<Response_TapForMana *>(rc.getResponseExtension())) {
            result.response = *re;
            result.hasResponse = true;
        }
        return result;
    }

    static Response::ResponseCode undoMana(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        return player->cmdUndoMana(cmd, rc, ges);
    }

    static QString reasonOf(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
    {
        const auto notices = noticesOf(ges, type);
        return notices.isEmpty() ? QString() : QString::fromStdString(notices.first().reason());
    }
};

class ForetellTest : public ActivateAbilityTest
{
protected:
    Server_Card *toHand(const QString &name)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(players[0], from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    if (qstrcmp(from, ZoneNames::HAND) == 0) {
                        return cards[i];
                    }
                    CardToMove move;
                    move.set_card_id(i);
                    GameEventStorage ges;
                    EXPECT_EQ(players[0]->moveCard(ges, zone(players[0], from), {&move},
                                                   zone(players[0], ZoneNames::HAND), 0, 0),
                              Response::RespOk);
                    return zone(players[0], ZoneNames::HAND)->getCards().last();
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    Server_Card *
    move(Server_Card *card, const char *from, const char *to, bool faceDown, GameEventStorage *use = nullptr)
    {
        CardToMove m;
        m.set_card_id(card->getId());
        m.set_face_down(faceDown);
        GameEventStorage local;
        GameEventStorage &ges = use ? *use : local;
        EXPECT_EQ(players[0]->moveCard(ges, zone(players[0], from), {&m}, zone(players[0], to), 0, 0),
                  Response::RespOk);
        return zone(players[0], to)->getCards().isEmpty() ? nullptr : zone(players[0], to)->getCards().last();
    }

    Server_Card *foretellWith(const QString &name, GameEventStorage &ges, bool expectOk = true)
    {
        Server_Card *card = toHand(name);
        if (!card) {
            return nullptr;
        }
        Command_MoveCard cmd;
        cmd.set_start_player_id(players[0]->getPlayerId());
        cmd.set_start_zone(ZoneNames::HAND);
        cmd.set_target_player_id(players[0]->getPlayerId());
        cmd.set_target_zone(ZoneNames::EXILE);
        cmd.set_x(0);
        cmd.set_y(0);
        cmd.set_intent(Command_MoveCard::INTENT_FORETELL);
        auto *m = cmd.mutable_cards_to_move()->add_card();
        m->set_card_id(card->getId());
        m->set_face_down(true);
        ResponseContainer rc(0);
        const Response::ResponseCode code = players[0]->cmdMoveCard(cmd, rc, ges);
        if (expectOk) {
            EXPECT_EQ(code, Response::RespOk);
        } else {
            EXPECT_NE(code, Response::RespOk);
        }
        return card;
    }

    static void setPool(Server_Player *player, const char *name, int value)
    {
        for (Server_Counter *c : player->getCounters()) {
            if (c->getName() == QLatin1String(name)) {
                ASSERT_TRUE(c->setCount(value) || c->getCount() == value);
                return;
            }
        }
        ADD_FAILURE() << "no counter " << name;
    }

    /// True when any event in @p ges names @p name (a face-down card must not be named).
    static bool names(const GameEventStorage &ges, const QString &name)
    {
        for (const auto *item : ges.getGameEventList()) {
            if (QString::fromStdString(item->getGameEvent().DebugString()).contains(name)) {
                return true;
            }
        }
        return false;
    }

    Server_Card *foretell(const QString &name = QStringLiteral("Test Foreteller"))
    {
        GameEventStorage ges;
        return foretellWith(name, ges);
    }

    Response_PayCost preview(Server_Card *spell, Response::ResponseCode *code = nullptr)
    {
        Command_PayCost pay;
        pay.set_card_id(spell->getId());
        pay.set_preview(true);
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode result = players[0]->cmdPayCost(pay, rc, ges);
        if (code) {
            *code = result;
        } else {
            EXPECT_EQ(result, Response::RespOk);
        }
        auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension());
        return re ? *re : Response_PayCost();
    }

    static bool hasIssue(const Response_PayCost &re, const char *text)
    {
        for (const std::string &issue : re.issues()) {
            if (QString::fromStdString(issue).contains(QLatin1String(text))) {
                return true;
            }
        }
        return false;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode arrowTo(Server_Player *player, Server_Card *from, Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(player->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(from->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    /// The copy of a spell on the stack: the token card that ceases to exist when it leaves.
    static Server_Card *copyOn(Server_Player *player)
    {
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->getDestroyOnZoneChange() && !card->isOfferedTrigger() && !card->isOfferedAbility()) {
                return card;
            }
        }
        return nullptr;
    }
};

TEST_F(ForetellTest, FaceDownHandToExileForetellsTheCard)
{
    startGame();
    Server_Card *card = foretell();
    ASSERT_NE(card, nullptr);
    EXPECT_TRUE(card->getFaceDown());
    EXPECT_EQ(card->getForetoldEpoch(), game->getTurnEpoch());
}

TEST_F(ForetellTest, FaceUpExileOrANonForetellCardIsNotForetold)
{
    startGame();
    Server_Card *up = move(toHand(QStringLiteral("Test Foreteller")), ZoneNames::HAND, ZoneNames::EXILE, false);
    ASSERT_NE(up, nullptr);
    EXPECT_EQ(up->getForetoldEpoch(), -1);
    GameEventStorage ges;
    Server_Card *plain = foretellWith(QStringLiteral("Test Plain Spell"), ges, /*expectOk=*/false);
    ASSERT_NE(plain, nullptr);
    EXPECT_EQ(plain->getZone()->getName(), QString(ZoneNames::HAND)) << "a refused foretell leaves it in hand";
    EXPECT_EQ(plain->getForetoldEpoch(), -1);
    EXPECT_TRUE(reasonOf(ges, Event_GameLogNotice::RESOLVE_REFUSED).contains(QStringLiteral("foretell")));
}

TEST_F(ForetellTest, AutomationOffRecordsNothing)
{
    startGame(false);
    GameEventStorage ges;
    Server_Card *card = foretellWith(QStringLiteral("Test Foreteller"), ges, /*expectOk=*/false);
    ASSERT_NE(card, nullptr);
    EXPECT_EQ(card->getZone()->getName(), QString(ZoneNames::HAND));
    EXPECT_FALSE(card->getFaceDown());
    EXPECT_EQ(card->getForetoldEpoch(), -1);
}

TEST_F(ForetellTest, OnlyTheActivePlayerCanForetell)
{
    startGame();
    game->setActivePlayer(1);
    GameEventStorage otherTurn;
    Server_Card *card = foretellWith(QStringLiteral("Test Foreteller"), otherTurn, /*expectOk=*/false);
    ASSERT_NE(card, nullptr);
    EXPECT_EQ(card->getZone()->getName(), QString(ZoneNames::HAND));
    EXPECT_FALSE(card->getFaceDown());
    EXPECT_EQ(card->getForetoldEpoch(), -1); // CR 702.143a: not foretold on another player's turn
    EXPECT_TRUE(reasonOf(otherTurn, Event_GameLogNotice::RESOLVE_REFUSED).contains(QStringLiteral("foretell")));
    game->setActivePlayer(0);
    GameEventStorage ownTurn;
    card = foretellWith(QStringLiteral("Test Foreteller"), ownTurn);
    ASSERT_NE(card, nullptr);
    EXPECT_TRUE(card->getFaceDown());
    EXPECT_EQ(card->getForetoldEpoch(), game->getTurnEpoch());
}

TEST_F(ForetellTest, CannotBeCastTheTurnItWasForetold)
{
    startGame();
    Server_Card *card = foretell();
    ASSERT_NE(card, nullptr);
    move(card, ZoneNames::EXILE, ZoneNames::STACK, false);
    Server_Card *spell = zone(players[0], ZoneNames::STACK)->getCards().last();
    EXPECT_EQ(spell->getCastFromZone(), QString(ZoneNames::EXILE));
    Response::ResponseCode code = Response::RespOk;
    preview(spell, &code);
    EXPECT_NE(code, Response::RespOk); // refused: nothing is priced the turn it was foretold
}

TEST_F(ForetellTest, CastOnALaterTurnIsPricedWithTheForetellCost)
{
    startGame();
    Server_Card *card = foretell();
    ASSERT_NE(card, nullptr);
    game->setActivePlayer(1);
    game->setActivePlayer(0);
    Server_Card *spell = move(card, ZoneNames::EXILE, ZoneNames::STACK, false);
    ASSERT_NE(spell, nullptr);
    EXPECT_EQ(spell->getForetoldEpoch(), card->getForetoldEpoch());
    const Response_PayCost re = preview(spell);
    EXPECT_EQ(re.cost(), "R");
    EXPECT_TRUE(hasIssue(re, "Foretell cost"));
}

TEST_F(ForetellTest, ForetoldStateEndsOnAnyOtherZoneChange)
{
    startGame();
    Server_Card *card = foretell();
    ASSERT_NE(card, nullptr);
    Server_Card *back = move(card, ZoneNames::EXILE, ZoneNames::HAND, false);
    ASSERT_NE(back, nullptr);
    EXPECT_EQ(back->getForetoldEpoch(), -1);
    // Cast, then countered into the graveyard: no longer foretold, and a fresh cast from the graveyard has no foretell
    // price.
    Server_Card *again = foretell();
    game->setActivePlayer(1);
    game->setActivePlayer(0);
    Server_Card *spell = move(again, ZoneNames::EXILE, ZoneNames::STACK, false);
    ASSERT_NE(spell, nullptr);
    Server_Card *grave = move(spell, ZoneNames::STACK, ZoneNames::GRAVE, false);
    ASSERT_NE(grave, nullptr);
    EXPECT_EQ(grave->getForetoldEpoch(), -1);
}

TEST_F(ForetellTest, ForetoldStateEndsWhenTheSpellIsTakenBackToExile)
{
    startGame();
    Server_Card *card = foretell();
    ASSERT_NE(card, nullptr);
    const int epoch = card->getForetoldEpoch();
    game->setActivePlayer(1);
    game->setActivePlayer(0);
    Server_Card *spell = move(card, ZoneNames::EXILE, ZoneNames::STACK, false);
    ASSERT_NE(spell, nullptr);
    EXPECT_EQ(spell->getForetoldEpoch(), epoch);
    // Taking the spell back into exile (an undo or a manual drag) is a zone change like any other.
    Server_Card *exiled = move(spell, ZoneNames::STACK, ZoneNames::EXILE, true);
    ASSERT_NE(exiled, nullptr);
    EXPECT_EQ(exiled->getForetoldEpoch(), -1);
}

#define NEED_SCRIPTS()                                                                                                 \
    if (realScript("s/saw_it_coming.txt").isEmpty() || realScript("d/doomskar.txt").isEmpty()) {                       \
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";                                                                   \
    }

// A manual face-down move with no Foretell request is a plain move: no mana is spent and the card is not foretold.
TEST_F(ForetellTest, ManualFaceDownMoveSpendsNoManaAndIsNotForetold)
{
    NEED_SCRIPTS();
    startGame();
    setPool(players[0], "x", 2);
    GameEventStorage ges;
    Server_Card *handCard = toHand(QStringLiteral("Saw It Coming"));
    ASSERT_NE(handCard, nullptr);
    Command_MoveCard cmd; // a manual move: no explicit intent
    cmd.set_start_player_id(players[0]->getPlayerId());
    cmd.set_start_zone(ZoneNames::HAND);
    cmd.set_target_player_id(players[0]->getPlayerId());
    cmd.set_target_zone(ZoneNames::EXILE);
    cmd.set_x(0);
    cmd.set_y(0);
    auto *m = cmd.mutable_cards_to_move()->add_card();
    m->set_card_id(handCard->getId());
    m->set_face_down(true);
    ResponseContainer rc(0);
    ASSERT_EQ(players[0]->cmdMoveCard(cmd, rc, ges), Response::RespOk);
    Server_Card *card = zone(players[0], ZoneNames::EXILE)->getCards().last();
    EXPECT_TRUE(card->getFaceDown());
    EXPECT_EQ(card->getForetoldEpoch(), -1);
    EXPECT_EQ(totalPool(players[0]), 2) << "a plain move charges nothing";
    EXPECT_TRUE(reasonOf(ges, Event_GameLogNotice::RESOLVE_REFUSED).contains(QStringLiteral("Foretell")));
}

// FORETELL-PAY: Saw It Coming foretold with exactly {2} floating spends it; undo mana refunds it and returns the card
// to hand, and nothing names the face-down card.
TEST_F(ForetellTest, SawItComingForetellSpendsTwoAndUndoReturnsItToHand)
{
    NEED_SCRIPTS();
    startGame();
    setPool(players[0], "u", 1);
    setPool(players[0], "x", 1);
    GameEventStorage ges;
    Server_Card *card = foretellWith(QStringLiteral("Saw It Coming"), ges);
    ASSERT_NE(card, nullptr);
    EXPECT_TRUE(card->getFaceDown());
    EXPECT_EQ(card->getForetoldEpoch(), game->getTurnEpoch());
    EXPECT_EQ(totalPool(players[0]), 0);
    ASSERT_EQ(noticesOf(ges, Event_GameLogNotice::COST_PAID).size(), 1);
    EXPECT_EQ(noticesOf(ges, Event_GameLogNotice::COST_PAID).first().value(), 2);
    EXPECT_FALSE(names(ges, QStringLiteral("Saw It Coming")));

    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    GameEventStorage undoGes;
    ASSERT_EQ(undoMana(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(pool(players[0], "u"), 1);
    EXPECT_EQ(pool(players[0], "x"), 1);
    EXPECT_TRUE(zone(players[0], ZoneNames::EXILE)->getCards().isEmpty());
    ASSERT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore + 1);
    Server_Card *back = zone(players[0], ZoneNames::HAND)->getCards().last();
    EXPECT_EQ(back->getName(), QStringLiteral("Saw It Coming"));
    EXPECT_EQ(back->getForetoldEpoch(), -1);
}

// Undo is refused once the foretold card has left exile (here: cast on a later turn); the payment stays.
TEST_F(ForetellTest, SawItComingUndoRefusedAfterTheCardLeftExile)
{
    NEED_SCRIPTS();
    startGame();
    setPool(players[0], "x", 2);
    GameEventStorage ges;
    Server_Card *card = foretellWith(QStringLiteral("Saw It Coming"), ges);
    ASSERT_NE(card, nullptr);
    game->setActivePlayer(1);
    game->setActivePlayer(0);
    Server_Card *spell = move(card, ZoneNames::EXILE, ZoneNames::STACK, false);
    ASSERT_NE(spell, nullptr);
    const Response_PayCost re = preview(spell);
    EXPECT_EQ(re.cost(), "1 U");
    GameEventStorage undoGes;
    EXPECT_NE(undoMana(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(totalPool(players[0]), 0);
}

// Doomskar with a mixed pool of three: more than one way to pay {2}, so nothing is spent and a notice says to pay by
// hand; the card is still foretold and later priced {1}{W}{W}.
TEST_F(ForetellTest, DoomskarMixedPoolIsLeftToThePlayer)
{
    NEED_SCRIPTS();
    startGame();
    setPool(players[0], "w", 1);
    setPool(players[0], "u", 1);
    setPool(players[0], "r", 1);
    GameEventStorage ges;
    Server_Card *card = foretellWith(QStringLiteral("Doomskar"), ges);
    ASSERT_NE(card, nullptr);
    EXPECT_EQ(card->getForetoldEpoch(), game->getTurnEpoch());
    EXPECT_EQ(totalPool(players[0]), 3);
    EXPECT_TRUE(reasonOf(ges, Event_GameLogNotice::RESOLVE_REFUSED).contains(QStringLiteral("pay {2} by hand")));
    EXPECT_FALSE(names(ges, QStringLiteral("Doomskar")));
    game->setActivePlayer(1);
    game->setActivePlayer(0);
    Server_Card *spell = move(card, ZoneNames::EXILE, ZoneNames::STACK, false);
    ASSERT_NE(spell, nullptr);
    EXPECT_EQ(preview(spell).cost(), "1 W W");
}

// Doomskar with an empty pool: the move still happens, foretold, with a pay-by-hand notice.
TEST_F(ForetellTest, DoomskarEmptyPoolStillForetells)
{
    NEED_SCRIPTS();
    startGame();
    GameEventStorage ges;
    Server_Card *card = foretellWith(QStringLiteral("Doomskar"), ges);
    ASSERT_NE(card, nullptr);
    EXPECT_EQ(card->getForetoldEpoch(), game->getTurnEpoch());
    EXPECT_TRUE(reasonOf(ges, Event_GameLogNotice::RESOLVE_REFUSED).contains(QStringLiteral("short")));
}

// Automation off: the action is refused before the move and nothing is charged.
TEST_F(ForetellTest, NothingChargedWithAutomationOff)
{
    NEED_SCRIPTS();
    startGame(false);
    setPool(players[0], "x", 2);
    GameEventStorage ges;
    Server_Card *card = foretellWith(QStringLiteral("Saw It Coming"), ges, /*expectOk=*/false);
    ASSERT_NE(card, nullptr);
    EXPECT_EQ(card->getZone()->getName(), QString(ZoneNames::HAND));
    EXPECT_EQ(totalPool(players[0]), 2);
    EXPECT_TRUE(reasonOf(ges, Event_GameLogNotice::RESOLVE_REFUSED).contains(QStringLiteral("automated")));
}

TEST_F(ForetellTest, NothingChargedOnAnotherPlayersTurn)
{
    NEED_SCRIPTS();
    startGame();
    game->setActivePlayer(1);
    setPool(players[0], "x", 2);
    GameEventStorage ges2;
    Server_Card *card = foretellWith(QStringLiteral("Saw It Coming"), ges2, /*expectOk=*/false);
    ASSERT_NE(card, nullptr);
    EXPECT_EQ(card->getZone()->getName(), QString(ZoneNames::HAND));
    EXPECT_EQ(totalPool(players[0]), 2);
    EXPECT_TRUE(reasonOf(ges2, Event_GameLogNotice::RESOLVE_REFUSED).contains(QStringLiteral("foretell")));
}

TEST(ForetellSpec, ForetellKeywordIsRecognisedWithItsCost)
{
    const rules::AltCastSpec spec = rules::AltCastSpec::parse(QStringLiteral("Foretell:1 U"));
    EXPECT_EQ(spec.kind, rules::AltCastSpec::Foretell);
    EXPECT_TRUE(spec.isSupported());
    EXPECT_FALSE(rules::AltCastSpec::parse(QStringLiteral("Foretell")).isSupported());
}

// FORETELL-COST: a ReduceCost static naming Static.Foretelling (Cosmos Charger) makes foretelling cost {1}.
TEST_F(ForetellTest, AForetellCostChangerPricesTheCost)
{
    startGame();
    ASSERT_NE(put(players[0], QStringLiteral("Test Charger")), nullptr);
    setPool(players[0], "x", 2);
    GameEventStorage ges;
    Server_Card *card = foretellWith(QStringLiteral("Test Foreteller"), ges);
    ASSERT_NE(card, nullptr);
    EXPECT_EQ(card->getForetoldEpoch(), game->getTurnEpoch());
    EXPECT_EQ(totalPool(players[0]), 1) << "the ReduceCost static took {1} off the {2}";
    ASSERT_EQ(noticesOf(ges, Event_GameLogNotice::COST_PAID).size(), 1);
    EXPECT_EQ(noticesOf(ges, Event_GameLogNotice::COST_PAID).first().value(), 1);
}

// A spell cost changer (Helm of Awakening: "spells cost {1} less") is no price for the foretell {2}: foretelling is
// a special action (CR 702.143a, 116.2h), not casting a spell.
TEST_F(ForetellTest, APlainSpellCostChangerDoesNotPriceForetelling)
{
    startGame();
    ASSERT_NE(put(players[0], QStringLiteral("Test Helm")), nullptr);
    setPool(players[0], "x", 2);
    GameEventStorage ges;
    Server_Card *card = foretellWith(QStringLiteral("Test Foreteller"), ges);
    ASSERT_NE(card, nullptr);
    EXPECT_EQ(card->getForetoldEpoch(), game->getTurnEpoch());
    EXPECT_EQ(totalPool(players[0]), 0) << "the {2} is unchanged; only a Static.Foretelling static reduces it";
}

// FORETELL-ANY-TURN: a ForetellAnyTurn static (Cosmos Charger) lets its controller foretell on another turn.
TEST_F(ForetellTest, ForetellAnyTurnAllowsForetellingOnAnotherTurn)
{
    startGame();
    ASSERT_NE(put(players[0], QStringLiteral("Test Charger")), nullptr);
    game->setActivePlayer(1);
    Server_Card *card = foretell();
    ASSERT_NE(card, nullptr);
    EXPECT_TRUE(card->getFaceDown());
    EXPECT_EQ(card->getForetoldEpoch(), game->getTurnEpoch());
}

// KW-FORETELL: `Condition$ Foretold` holds for a spell cast on a later turn after being foretold: the link runs.
TEST_F(ForetellTest, AForetoldSpellRunsItsForetoldLink)
{
    startGame();
    setPool(players[0], "x", 2); // the foretell special action costs {2}
    GameEventStorage ges;
    Server_Card *card = foretellWith(QStringLiteral("Test Gated Foreteller"), ges);
    ASSERT_NE(card, nullptr);
    game->setActivePlayer(1);
    game->setActivePlayer(0); // a later turn
    Server_Card *spell = move(card, ZoneNames::EXILE, ZoneNames::STACK, false);
    ASSERT_NE(spell, nullptr);
    ASSERT_GE(spell->getForetoldEpoch(), 0) << "the spell stays foretold while it is cast";

    const int before = players[0]->getLifeTotal();
    GameEventStorage resolveGes;
    ASSERT_EQ(resolve(players[0], spell, resolveGes), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), before + 5) << "2 always, 3 more from the Foretold link";
}

// The same spell cast from hand was never foretold: the Foretold link is skipped.
TEST_F(ForetellTest, ASpellCastFromHandSkipsItsForetoldLink)
{
    startGame();
    Server_Card *card = toHand(QStringLiteral("Test Gated Foreteller"));
    ASSERT_NE(card, nullptr);
    Server_Card *spell = move(card, ZoneNames::HAND, ZoneNames::STACK, false);
    ASSERT_NE(spell, nullptr);
    EXPECT_EQ(spell->getForetoldEpoch(), -1);

    const int before = players[0]->getLifeTotal();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), before + 2);
}

// `Count$Foretold.1.0` picks the side of a Branch the same way.
TEST_F(ForetellTest, ABranchReadsWhetherTheSpellWasForetold)
{
    startGame();
    setPool(players[0], "x", 2);
    GameEventStorage ges;
    Server_Card *card = foretellWith(QStringLiteral("Test Forked Foreteller"), ges);
    ASSERT_NE(card, nullptr);
    game->setActivePlayer(1);
    game->setActivePlayer(0); // a later turn
    Server_Card *spell = move(card, ZoneNames::EXILE, ZoneNames::STACK, false);
    ASSERT_NE(spell, nullptr);
    const int before = players[0]->getLifeTotal();
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), before + 5);
}

TEST_F(ForetellTest, ABranchReadsThatTheSpellWasNotForetold)
{
    startGame();
    Server_Card *spell =
        move(toHand(QStringLiteral("Test Forked Foreteller")), ZoneNames::HAND, ZoneNames::STACK, false);
    ASSERT_NE(spell, nullptr);
    const int before = players[0]->getLifeTotal();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), before + 2);
}

// A copy keeps the original's choices (707.10), the foretell state among them: its Foretold link runs too.
TEST_F(ForetellTest, ACopyOfAForetoldSpellKeepsTheForetoldState)
{
    startGame();
    setPool(players[0], "x", 2);
    GameEventStorage ges;
    Server_Card *card = foretellWith(QStringLiteral("Test Gated Foreteller"), ges);
    ASSERT_NE(card, nullptr);
    game->setActivePlayer(1);
    game->setActivePlayer(0);
    Server_Card *spell = move(card, ZoneNames::EXILE, ZoneNames::STACK, false);
    ASSERT_NE(spell, nullptr);

    Server_Card *twin = toHand(QStringLiteral("Test Twin"));
    ASSERT_NE(twin, nullptr);
    ASSERT_NE(move(twin, ZoneNames::HAND, ZoneNames::STACK, false), nullptr);
    Server_Card *twinSpell = nullptr;
    for (Server_Card *onStack : zone(players[0], ZoneNames::STACK)->getCards()) {
        if (onStack->getId() == twin->getId()) {
            twinSpell = onStack;
        }
    }
    ASSERT_NE(twinSpell, nullptr);
    ASSERT_EQ(arrowTo(players[0], twinSpell, spell), Response::RespOk);
    GameEventStorage copyGes;
    ASSERT_EQ(resolve(players[0], twinSpell, copyGes), Response::RespOk);
    EXPECT_TRUE(reasonOf(copyGes, Event_GameLogNotice::RESOLVE_REFUSED).isEmpty())
        << reasonOf(copyGes, Event_GameLogNotice::RESOLVE_REFUSED).toStdString();

    Server_Card *copy = copyOn(players[0]);
    ASSERT_NE(copy, nullptr);
    EXPECT_EQ(copy->getForetoldEpoch(), spell->getForetoldEpoch());
    const int before = players[0]->getLifeTotal();
    GameEventStorage resolveGes;
    ASSERT_EQ(resolve(players[0], copy, resolveGes), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), before + 5) << "the copy is foretold too";
}

} // namespace
