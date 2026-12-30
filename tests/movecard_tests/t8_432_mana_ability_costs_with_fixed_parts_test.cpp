/** @file t8_432_mana_ability_costs_with_fixed_parts_test.cpp
 *  @brief t8-432 mana ability costs with fixed parts: `CollectEvidence<N>` as a mana ability's cost is a graveyard
 *  pick judged by the picked cards' summed mana value (any number of cards), not by a fixed count; the picked cards
 *  are exiled, and undo returns all of them as one unit. Scripts are made up cards in Forge syntax.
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
#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/rules/script_support.h>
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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"mountain", "Name:Mountain\nTypes:Basic Land Mountain\n"},
    {"wastes", "Name:Wastes\nTypes:Basic Land\nA:AB$ Mana | Cost$ T | Produced$ C\n"},
    // T8-976: note the mana type spent on the activation, add one mana of it later.
    {"amulet", "Name:Test Amulet\nManaCost:0\nTypes:Artifact\n"
               "A:AB$ PutCounter | Cost$ 1 T | RememberCostMana$ True | CounterType$ CHARGE | CounterNum$ 1 | "
               "CheckSVar$ X | SVarCompare$ EQ0\nSVar:X:Count$CardCounters.CHARGE\n"
               "A:AB$ Mana | Cost$ T SubCounter<1/CHARGE> | Produced$ Special LastNotedType\n"},
    // The plain shape: a mana ability whose cost is `T` plus collecting evidence.
    {"evidencealtar", "Name:Test Evidence Altar\nManaCost:2\nTypes:Artifact\n"
                      "A:AB$ Mana | Cost$ T CollectEvidence<3> | Produced$ C\n"},
    // The printed shape (Cryptex): any colour, with a counter rider after the mana.
    {"evidenceany", "Name:Test Evidence Any\nManaCost:2\nTypes:Artifact\n"
                    "A:AB$ Mana | Cost$ T CollectEvidence<3> | Produced$ Any | SubAbility$ DBPutCounter\n"
                    "SVar:DBPutCounter:DB$ PutCounter | Defined$ Self | CounterType$ charge | CounterNum$ 1\n"},
    // Evidence fodder with a known mana value: 1, 2 and 4.
    {"fodderone", "Name:Test Fodder One\nManaCost:1\nTypes:Creature Bear\nPT:1/1\n"},
    {"foddertwo", "Name:Test Fodder Two\nManaCost:2\nTypes:Creature Bear\nPT:2/2\n"},
    {"fodderfour", "Name:Test Fodder Four\nManaCost:4\nTypes:Sorcery\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Evidence Altar", "Test Evidence Any", "Test Fodder One", "Test Fodder Two",
                             "Test Fodder Four", "Test Amulet"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Mountain", "main");
        deck.addCard("Wastes", "main");
    }
    return deck.writeToString_Native().toStdString();
}

/// The reasons a whole face is not automated (empty: it is).
QStringList supportReasons(const char *text)
{
    const rules::FaceSupport support =
        rules::checkSupport(rules::CardScript::parse(QString::fromLatin1(text)).faces[0]);
    QStringList reasons = support.vetoReasons;
    for (const rules::AbilitySupport &ability : support.abilities) {
        reasons += ability.reasons;
    }
    return reasons;
}

class CollectEvidenceTest : public ::testing::Test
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
                          .commanderRules = false,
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
    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() != name) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *moved : zone(player, to)->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Puts @p name in @p player's graveyard and returns it (the altar is put on the table first).
    static Server_Card *putInGrave(Server_Player *player, const QString &name)
    {
        Server_Card *card = put(player, name, ZoneNames::TABLE);
        if (!card) {
            return nullptr;
        }
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::TABLE), {&move}, zone(player, ZoneNames::GRAVE), 0, 0),
                  Response::RespOk);
        return card;
    }

    static bool inZone(Server_Player *player, const char *zoneName, const QString &name)
    {
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            if (card->getName() == name) {
                return true;
            }
        }
        return false;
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

    struct Tapped
    {
        Response::ResponseCode code;
        Response_TapForMana response;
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
        Tapped result{player->cmdTapForMana(cmd, rc, ges), {}};
        if (auto *re = dynamic_cast<Response_TapForMana *>(rc.getResponseExtension())) {
            result.response = *re;
        }
        return result;
    }

    static Response::ResponseCode undoMana(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        return player->cmdUndoMana(cmd, rc, ges);
    }

    static QStringList idsOf(const QList<Server_Card *> &cards)
    {
        QStringList ids;
        for (const Server_Card *card : cards) {
            ids << QString::number(card->getId());
        }
        return ids;
    }
};

// The parser reads `CollectEvidence<N>` as the graveyard pick the mana path runs, with its counter rider.
TEST(CollectEvidenceParse, ManaCostWithCollectEvidenceIsSupported)
{
    EXPECT_TRUE(supportReasons("Name:Test\nTypes:Artifact\nA:AB$ Mana | Cost$ T CollectEvidence<3> | Produced$ Any\n")
                    .isEmpty());
    EXPECT_TRUE(supportReasons("Name:Test\nTypes:Artifact\nA:AB$ Mana | Cost$ T CollectEvidence<3> | Produced$ Any | "
                               "SubAbility$ DBPutCounter\nSVar:DBPutCounter:DB$ PutCounter | Defined$ Self | "
                               "CounterType$ charge | CounterNum$ 1\n")
                    .isEmpty());
}

TEST(CollectEvidenceParse, AnUnannouncedAmountStaysManual)
{
    // X is announced by the player, and the cost has no X to announce it through.
    EXPECT_EQ(supportReasons("Name:Test\nTypes:Artifact\nA:AB$ Mana | Cost$ T CollectEvidence<X> | Produced$ Any\n"
                             "SVar:X:Count$Valid Artifact.YouCtrl\n"),
              QStringList{QStringLiteral("mana-cost:CollectEvidence<X>")});
}

// A single card whose mana value is the whole amount pays the cost; undo returns it.
TEST_F(CollectEvidenceTest, OneCardOfEnoughManaValuePaysItAndUndoReturnsIt)
{
    startGame();
    Server_Card *altar = put(players[0], "Test Evidence Altar");
    Server_Card *fodder = putInGrave(players[0], "Test Fodder Four");
    ASSERT_NE(altar, nullptr);
    ASSERT_NE(fodder, nullptr);

    GameEventStorage ask;
    const Tapped asked = tap(players[0], altar, ask);
    ASSERT_EQ(asked.code, Response::RespOk);
    ASSERT_TRUE(asked.response.needs_choice());
    ASSERT_EQ(asked.response.sacrifice_candidates_size(), 1);
    EXPECT_EQ(asked.response.sacrifice_candidates(0), fodder->getId());

    GameEventStorage ges;
    ASSERT_EQ(tap(players[0], altar, ges, 0, {QString::number(fodder->getId())}).code, Response::RespOk);
    EXPECT_TRUE(altar->getTapped());
    EXPECT_TRUE(inZone(players[0], ZoneNames::EXILE, "Test Fodder Four"));
    EXPECT_FALSE(inZone(players[0], ZoneNames::GRAVE, "Test Fodder Four"));
    EXPECT_EQ(pool(players[0], "x"), 1);

    GameEventStorage undo;
    ASSERT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_TRUE(inZone(players[0], ZoneNames::GRAVE, "Test Fodder Four"));
    EXPECT_FALSE(inZone(players[0], ZoneNames::EXILE, "Test Fodder Four"));
    EXPECT_FALSE(altar->getTapped());
    EXPECT_EQ(pool(players[0], "x"), 0);
}

// Any number of cards: 1 + 2 reaches 3, both are exiled, and one undo returns both.
TEST_F(CollectEvidenceTest, SeveralCardsSumToTheAmountAndUndoIsOneUnit)
{
    startGame();
    Server_Card *altar = put(players[0], "Test Evidence Altar");
    Server_Card *one = putInGrave(players[0], "Test Fodder One");
    Server_Card *two = putInGrave(players[0], "Test Fodder Two");
    ASSERT_NE(one, nullptr);
    ASSERT_NE(two, nullptr);

    GameEventStorage ask;
    const Tapped asked = tap(players[0], altar, ask);
    ASSERT_EQ(asked.code, Response::RespOk);
    ASSERT_TRUE(asked.response.needs_choice());
    EXPECT_EQ(asked.response.sacrifice_candidates_size(), 2);

    GameEventStorage ges;
    ASSERT_EQ(tap(players[0], altar, ges, 0, {QString::number(one->getId()), QString::number(two->getId())}).code,
              Response::RespOk);
    EXPECT_TRUE(inZone(players[0], ZoneNames::EXILE, "Test Fodder One"));
    EXPECT_TRUE(inZone(players[0], ZoneNames::EXILE, "Test Fodder Two"));
    EXPECT_EQ(pool(players[0], "x"), 1);

    GameEventStorage undo;
    ASSERT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_TRUE(inZone(players[0], ZoneNames::GRAVE, "Test Fodder One"));
    EXPECT_TRUE(inZone(players[0], ZoneNames::GRAVE, "Test Fodder Two"));
    EXPECT_FALSE(inZone(players[0], ZoneNames::EXILE, "Test Fodder One"));
    EXPECT_FALSE(inZone(players[0], ZoneNames::EXILE, "Test Fodder Two"));
}

// Picks whose total is short are refused, and nothing changes.
TEST_F(CollectEvidenceTest, PicksBelowTheAmountAreRefused)
{
    startGame();
    Server_Card *altar = put(players[0], "Test Evidence Altar");
    Server_Card *one = putInGrave(players[0], "Test Fodder One");
    Server_Card *two = putInGrave(players[0], "Test Fodder Two");
    ASSERT_NE(one, nullptr);
    ASSERT_NE(two, nullptr);

    GameEventStorage ges;
    EXPECT_EQ(tap(players[0], altar, ges, 0, {QString::number(one->getId())}).code, Response::RespContextError);
    EXPECT_FALSE(altar->getTapped());
    EXPECT_TRUE(inZone(players[0], ZoneNames::GRAVE, "Test Fodder One"));
    EXPECT_EQ(pool(players[0], "x"), 0);
}

// When the whole graveyard cannot reach the amount, the activation is refused before any pick.
TEST_F(CollectEvidenceTest, AGraveyardTooSmallIsRefused)
{
    startGame();
    Server_Card *altar = put(players[0], "Test Evidence Altar");
    ASSERT_NE(putInGrave(players[0], "Test Fodder One"), nullptr);

    GameEventStorage ges;
    const Tapped refused = tap(players[0], altar, ges);
    EXPECT_EQ(refused.code, Response::RespContextError);
    EXPECT_FALSE(refused.response.needs_choice());
    EXPECT_FALSE(altar->getTapped());
}

// The printed shape (Cryptex): any colour, then the counter rider runs with the mana.
TEST_F(CollectEvidenceTest, AnyColourWithACounterRiderRuns)
{
    startGame();
    Server_Card *altar = put(players[0], "Test Evidence Any");
    Server_Card *one = putInGrave(players[0], "Test Fodder One");
    Server_Card *two = putInGrave(players[0], "Test Fodder Two");
    ASSERT_NE(altar, nullptr);
    ASSERT_NE(one, nullptr);
    ASSERT_NE(two, nullptr);
    const int charge = altar->counterIdForType(QStringLiteral("charge"));

    GameEventStorage ges;
    ASSERT_EQ(tap(players[0], altar, ges, 0,
                  {QStringLiteral("R"), QString::number(one->getId()), QString::number(two->getId())})
                  .code,
              Response::RespOk);
    EXPECT_EQ(pool(players[0], "r"), 1);
    EXPECT_TRUE(inZone(players[0], ZoneNames::EXILE, "Test Fodder One"));
    EXPECT_TRUE(inZone(players[0], ZoneNames::EXILE, "Test Fodder Two"));
    EXPECT_EQ(altar->getCounter(charge), 1);

    GameEventStorage undo;
    ASSERT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_EQ(pool(players[0], "r"), 0);
    EXPECT_TRUE(inZone(players[0], ZoneNames::GRAVE, "Test Fodder One"));
    EXPECT_TRUE(inZone(players[0], ZoneNames::GRAVE, "Test Fodder Two"));
    EXPECT_EQ(altar->getCounter(charge), 0);
}

} // namespace

// ---- T8-976: Jeweled Amulet notes the mana type spent and adds one mana of it ----

TEST(NotedManaParse, JeweledAmuletIsSupported)
{
    EXPECT_TRUE(supportReasons(kScripts[2][1]).isEmpty()) << supportReasons(kScripts[2][1]).join(", ").toStdString();
}

class NotedManaTest : public CollectEvidenceTest
{
protected:
    /// Taps a land for its mana, activates the amulet (index 0) paying {1} from the pool and resolves it.
    void activateWith(Server_Card *amulet, Server_Card *land)
    {
        GameEventStorage tapGes;
        ASSERT_EQ(tap(players[0], land, tapGes).code, Response::RespOk);
        Command_ActivateAbility cmd;
        cmd.set_card_id(amulet->getId());
        cmd.set_ability_index(0);
        cmd.set_pay_cost(true);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
        const QList<Server_Card *> stack = zone(players[0], ZoneNames::STACK)->getCards();
        ASSERT_FALSE(stack.isEmpty());
        Command_ResolveCard resolve;
        resolve.set_card_id(stack.last()->getId());
        ResponseContainer rc2(0);
        GameEventStorage ges2;
        ASSERT_EQ(players[0]->cmdResolveCard(resolve, rc2, ges2), Response::RespOk);
    }

    int chargeCounters(const Server_Card *card) const
    {
        return card->getCounters().value(card->counterIdForType("CHARGE"), 0);
    }
};

TEST_F(NotedManaTest, RedSpentAddsRedLaterAndColourlessAddsColourless)
{
    startGame();
    Server_Card *amulet = put(players[0], "Test Amulet");
    Server_Card *mountain = put(players[0], "Mountain");
    Server_Card *wastes = put(players[0], "Wastes");
    ASSERT_NE(amulet, nullptr);
    activateWith(amulet, mountain);
    EXPECT_EQ(chargeCounters(amulet), 1);
    ASSERT_FALSE(amulet->getNotedMana().isEmpty());
    EXPECT_EQ(amulet->getNotedMana().value(3), 1); // R

    amulet->setTapped(false);
    GameEventStorage ges;
    ASSERT_EQ(tap(players[0], amulet, ges, 0).code, Response::RespOk);
    EXPECT_EQ(chargeCounters(amulet), 0);
    EXPECT_EQ(pool(players[0], "r"), 1);

    // A second activation overwrites the note (the pool is emptied so the {1} comes from the Wastes).
    for (Server_Counter *c : players[0]->getCounters()) {
        (void)c->setCount(0);
    }
    amulet->setTapped(false);
    activateWith(amulet, wastes);
    EXPECT_EQ(amulet->getNotedMana().value(5), 1);
    EXPECT_EQ(amulet->getNotedMana().value(3), 0);
    amulet->setTapped(false);
    GameEventStorage ges2;
    ASSERT_EQ(tap(players[0], amulet, ges2, 0).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "x"), 1);
}

TEST_F(NotedManaTest, NothingNotedAddsNoMana)
{
    startGame();
    Server_Card *amulet = put(players[0], "Test Amulet");
    ASSERT_NE(amulet, nullptr);
    GameEventStorage ges;
    amulet->setCounter(amulet->counterIdForType("CHARGE"), 1);
    EXPECT_NE(tap(players[0], amulet, ges, 0).code, Response::RespOk);
    for (const char *name : {"w", "u", "b", "r", "g", "x"}) {
        EXPECT_LE(pool(players[0], name), 0) << name;
    }
}

TEST_F(NotedManaTest, AFlickeredAmuletForgetsTheNote)
{
    startGame();
    Server_Card *amulet = put(players[0], "Test Amulet");
    Server_Card *mountain = put(players[0], "Mountain");
    activateWith(amulet, mountain);
    ASSERT_FALSE(amulet->getNotedMana().isEmpty());
    CardToMove move;
    move.set_card_id(amulet->getId());
    GameEventStorage ges;
    ASSERT_EQ(
        players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&move}, zone(players[0], ZoneNames::HAND), 0, 0),
        Response::RespOk);
    Server_Card *again = put(players[0], "Test Amulet");
    ASSERT_NE(again, nullptr);
    EXPECT_TRUE(again->getNotedMana().isEmpty());
}

// ---- T8-1000: `TriggersWhenSpent$` on a Mana ability is refused, not run without its trigger ----

TEST(SpentTriggerRefusal, ATriggersWhenSpentManaLineIsRefusedUnlessItIsARunnableSpellCast)
{
    // t8-1001: a Draw / GainLife / Scry body behind a SpellCast line the server judges is run; any other is refused.
    const char *gilanra =
        ("Name:Gilanra\nTypes:Legendary Creature Elf Druid\nA:AB$ Mana | Cost$ T | Produced$ G | TriggersWhenSpent$ "
         "TrigSpent\nSVar:TrigSpent:Mode$ SpellCast | ValidCard$ Card.cmcGE6 | ValidActivatingPlayer$ You | Execute$ "
         "TrigDraw\nSVar:TrigDraw:DB$ Draw\n");
    EXPECT_FALSE(supportReasons(gilanra).contains(QStringLiteral("param:Mana.TriggersWhenSpent")))
        << supportReasons(gilanra).join(", ").toStdString();
    const char *opponent =
        ("Name:Gilanra\nTypes:Legendary Creature Elf Druid\nA:AB$ Mana | Cost$ T | Produced$ G | TriggersWhenSpent$ "
         "TrigSpent\nSVar:TrigSpent:Mode$ SpellCast | ValidCard$ Card.cmcGE6 | ValidActivatingPlayer$ Opponent | "
         "Execute$ TrigDraw\nSVar:TrigDraw:DB$ Draw\n");
    EXPECT_TRUE(supportReasons(opponent).contains(QStringLiteral("param:Mana.TriggersWhenSpent")))
        << supportReasons(opponent).join(", ").toStdString();
    const char *plain = ("Name:Test\nTypes:Artifact\nA:AB$ Mana | Cost$ T | Produced$ G\n");
    EXPECT_FALSE(supportReasons(plain).contains(QStringLiteral("param:Mana.TriggersWhenSpent")));
    EXPECT_TRUE(supportReasons(plain).isEmpty());
}
