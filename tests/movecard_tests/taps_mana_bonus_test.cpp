/** @file taps_mana_bonus_test.cpp
 *  @brief TapsForMana bonus: Any / Combo Any / SubAbility
 *         Uses made-up scripts only.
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
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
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

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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
    {"rock", "Name:Test Rock\nManaCost:1\nTypes:Artifact\nA:AB$ Mana | Cost$ T | Produced$ G\n"},
    {"anyenh", "Name:Test AnyEnh\nManaCost:2\nTypes:Artifact\n"
               "T:Mode$ TapsForMana | ValidCard$ Artifact | Activator$ You | Execute$ M | Static$ True\n"
               "SVar:M:DB$ Mana | Produced$ Any\n"},
    {"comboenh", "Name:Test ComboEnh\nManaCost:2\nTypes:Artifact\n"
                 "T:Mode$ TapsForMana | ValidCard$ Artifact | Activator$ You | Execute$ M | Static$ True\n"
                 "SVar:M:DB$ Mana | Produced$ Combo Any\n"},
    {"mountain", "Name:Test Mountain\nManaCost:\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ R\n"},
    {"gremlin",
     "Name:Barbflare Gremlin\nManaCost:3 R\nTypes:Creature Gremlin\nPT:3/2\nK:First Strike\nK:Haste\n"
     "T:Mode$ TapsForMana | ValidCard$ Land | PresentDefined$ Self | IsPresent$ Card.tapped | Execute$ TrigMana | "
     "TriggerZones$ Battlefield | Static$ True\n"
     "SVar:TrigMana:DB$ ManaReflected | ColorOrType$ Type | ReflectProperty$ Produced | Defined$ TriggeredActivator | "
     "SubAbility$ DBDealDamage\n"
     "SVar:DBDealDamage:DB$ DealDamage | Defined$ TriggeredActivator | DamageSource$ TriggeredCard | NumDmg$ 1\n"},
    {"cmdgremlin", "Name:Test CmdGremlin\nManaCost:2\nTypes:Artifact\n"
                   "T:Mode$ TapsForMana | ValidCard$ Land | Execute$ M | TriggerZones$ Command | Static$ True\n"
                   "SVar:M:DB$ ManaReflected | ColorOrType$ Type | ReflectProperty$ Produced | "
                   "Defined$ TriggeredActivator | SubAbility$ D\nSVar:D:DB$ DealDamage | Defined$ TriggeredActivator | "
                   "DamageSource$ TriggeredCard | NumDmg$ 1\n"},
    {"badgremlin", "Name:Test BadGremlin\nManaCost:2\nTypes:Artifact\n"
                   "T:Mode$ TapsForMana | ValidCard$ Land | Execute$ M | Static$ True\n"
                   "SVar:M:DB$ ManaReflected | ColorOrType$ Type | ReflectProperty$ Produced | "
                   "Defined$ TriggeredActivator | SubAbility$ D\nSVar:D:DB$ BogusEffect | Defined$ You\n"},
    {"yougremlin", "Name:Test YouGremlin\nManaCost:2\nTypes:Artifact\n"
                   "T:Mode$ TapsForMana | ValidCard$ Land | Execute$ M | Static$ True\n"
                   "SVar:M:DB$ ManaReflected | ColorOrType$ Type | ReflectProperty$ Produced | "
                   "Defined$ TriggeredActivator | SubAbility$ D\nSVar:D:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"sun", "Name:Test Sun\nManaCost:6\nTypes:Artifact\n"
            "T:Mode$ ManaAdded | ValidSource$ Land | ValidSA$ SpellAbility.ManaAbility | Produced$ ChosenColor | "
            "Player$ You | Execute$ TrigMana | Static$ True\n"
            "SVar:TrigMana:DB$ Mana | Produced$ Chosen | Amount$ 1\n"},
    {"subenh", "Name:Test SubEnh\nManaCost:2\nTypes:Artifact\n"
               "T:Mode$ TapsForMana | ValidCard$ Artifact | Activator$ You | Execute$ M | Static$ True\n"
               "SVar:M:DB$ Mana | Produced$ Any | SubAbility$ D\nSVar:D:DB$ Draw | NumCards$ 1\n"},
};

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

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Rock", "Test AnyEnh", "Test ComboEnh", "Test SubEnh", "Test Mountain", "Barbflare Gremlin",
          "Test CmdGremlin", "Test BadGremlin", "Test YouGremlin", "Test Sun"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 26; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TapsManaBonusTest : public ::testing::Test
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

    static int pool(Server_Player *player, const char *name)
    {
        for (const Server_Counter *c : player->getCounters()) {
            if (c->getName() == QString::fromLatin1(name)) {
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

    static Tapped
    tap(Server_Player *player, const Server_Card *card, GameEventStorage &ges, const QStringList &choice = {})
    {
        Command_TapForMana cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(0);
        for (const QString &c : choice) {
            cmd.add_choice(c.toStdString());
        }
        ResponseContainer rc(0);
        Tapped result;
        result.code = player->cmdTapForMana(cmd, rc, ges);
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

    void checkAnyBonus(const char *enhancer)
    {
        startGame();
        put(players[0], enhancer);
        Server_Card *rock = put(players[0], "Test Rock");
        GameEventStorage ges;
        const Tapped asked = tap(players[0], rock, ges);
        ASSERT_EQ(asked.code, Response::RespOk);
        ASSERT_TRUE(asked.response.needs_choice());
        ASSERT_EQ(asked.response.options_size(), 5);
        EXPECT_EQ(asked.response.options(0), "W");
        EXPECT_EQ(asked.response.options(4), "G");
        EXPECT_FALSE(rock->getTapped());
        EXPECT_NE(tap(players[0], rock, ges, {"X"}).code, Response::RespOk);
        ASSERT_EQ(tap(players[0], rock, ges, {"R"}).code, Response::RespOk);
        EXPECT_EQ(pool(players[0], "g"), 1);
        EXPECT_EQ(pool(players[0], "r"), 1);
        EXPECT_TRUE(rock->getTapped());
        GameEventStorage undo;
        EXPECT_EQ(undoMana(players[0], undo), Response::RespOk);
        EXPECT_EQ(pool(players[0], "g"), 0);
        EXPECT_EQ(pool(players[0], "r"), 0);
        EXPECT_FALSE(rock->getTapped());
    }
};

TEST_F(TapsManaBonusTest, AnyBonusAsksColourAndUndoes)
{
    checkAnyBonus("Test AnyEnh");
}

TEST_F(TapsManaBonusTest, ComboAnyBonusAsksColourAndUndoes)
{
    checkAnyBonus("Test ComboEnh");
}

TEST_F(TapsManaBonusTest, BonusWithSubAbilityRuns)
{
    // `DB$ Mana | Produced$ Any | SubAbility$ D` with `D:DB$ Draw`: the bonus adds the chosen mana and its rider draws
    // a card, as one unit; undo takes back the mana and the draw.
    startGame();
    put(players[0], "Test SubEnh");
    Server_Card *rock = put(players[0], "Test Rock");
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    GameEventStorage ges;
    const Tapped asked = tap(players[0], rock, ges);
    ASSERT_EQ(asked.code, Response::RespOk);
    ASSERT_TRUE(asked.response.needs_choice());
    EXPECT_FALSE(rock->getTapped());
    ASSERT_EQ(tap(players[0], rock, ges, {"R"}).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 1);
    EXPECT_EQ(pool(players[0], "r"), 1);
    EXPECT_TRUE(rock->getTapped());
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore + 1);
    GameEventStorage undo;
    EXPECT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 0);
    EXPECT_EQ(pool(players[0], "r"), 0);
    EXPECT_FALSE(rock->getTapped());
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore);
}

TEST_F(TapsManaBonusTest, BarbflareGremlinAddsReflectedManaAndDamagesTapper)
{
    // Another player's tapped Gremlin: a land tapped for R adds a second R and the land deals 1 damage to the tapper.
    startGame();
    Server_Card *gremlin = put(players[1], "Barbflare Gremlin");
    ASSERT_NE(gremlin, nullptr);
    gremlin->setTapped(true);
    Server_Card *land = put(players[0], "Test Mountain");
    const int lifeBefore = players[0]->getLifeTotal();
    GameEventStorage ges;
    ASSERT_EQ(tap(players[0], land, ges).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "r"), 2);
    EXPECT_EQ(players[0]->getLifeTotal(), lifeBefore - 1);
    for (const auto &n : noticesOf(ges, Event_GameLogNotice::RESOLVE_REFUSED)) {
        ADD_FAILURE() << n.reason();
    }
    GameEventStorage undo;
    EXPECT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_EQ(pool(players[0], "r"), 0);
    EXPECT_EQ(players[0]->getLifeTotal(), lifeBefore);
}

TEST_F(TapsManaBonusTest, BarbflareGremlinUntappedAddsNothing)
{
    startGame();
    put(players[1], "Barbflare Gremlin");
    Server_Card *land = put(players[0], "Test Mountain");
    const int lifeBefore = players[0]->getLifeTotal();
    GameEventStorage ges;
    ASSERT_EQ(tap(players[0], land, ges).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "r"), 1);
    EXPECT_EQ(players[0]->getLifeTotal(), lifeBefore);
}

TEST_F(TapsManaBonusTest, RiderOfCommandZoneBonusIsNotSilentlySkipped)
{
    // A rider with no battlefield permanent to source it cannot run: the bonus must not add its mana alone.
    startGame(true);
    put(players[0], "Test CmdGremlin", ZoneNames::COMMAND);
    Server_Card *land = put(players[0], "Test Mountain");
    const int lifeBefore = players[0]->getLifeTotal();
    GameEventStorage ges;
    const Tapped result = tap(players[0], land, ges);
    EXPECT_NE(result.code, Response::RespOk);
    EXPECT_FALSE(land->getTapped());
    EXPECT_EQ(pool(players[0], "r"), 0);
    EXPECT_EQ(players[0]->getLifeTotal(), lifeBefore);
    EXPECT_FALSE(noticesOf(ges, Event_GameLogNotice::MANA_REFUSED).isEmpty());
}

TEST_F(TapsManaBonusTest, RiderReadingTheHoldersYouIsNotRunForAnotherPlayersTap)
{
    // `Defined$ You` in a rider of a trigger any player's tap can fire means the trigger's controller, which the
    // rider runner does not resolve as: the tap is refused rather than gaining the tapper the life.
    startGame();
    put(players[1], "Test YouGremlin");
    Server_Card *land = put(players[0], "Test Mountain");
    const int lifeBefore = players[0]->getLifeTotal();
    GameEventStorage ges;
    EXPECT_NE(tap(players[0], land, ges).code, Response::RespOk);
    EXPECT_FALSE(land->getTapped());
    EXPECT_EQ(pool(players[0], "r"), 0);
    EXPECT_EQ(players[0]->getLifeTotal(), lifeBefore);
}

TEST_F(TapsManaBonusTest, AutoPayerLeavesALandWithABonusRiderAlone)
{
    // The payment path taps through apply(), where no rider runs, so a land that would owe a bonus rider's damage is
    // never a source the auto-payer picks, and a picked tap of it is refused as costing more than {T}.
    startGame();
    Server_Card *gremlin = put(players[1], "Barbflare Gremlin");
    ASSERT_NE(gremlin, nullptr);
    gremlin->setTapped(true);
    Server_Card *land = put(players[0], "Test Mountain");
    const QList<ManaSource> withGremlin = ManaTapper(game, players[0], server.library).sources();
    for (const ManaSource &source : withGremlin) {
        EXPECT_NE(source.cardId, land->getId());
    }
    gremlin->setTapped(false);
    bool found = false;
    for (const ManaSource &source : ManaTapper(game, players[0], server.library).sources()) {
        found = found || source.cardId == land->getId();
    }
    EXPECT_TRUE(found);
    gremlin->setTapped(true);
    const ManaTapResult checked = ManaTapper(game, players[0], server.library).check(land, 0, {}, QString());
    EXPECT_EQ(checked.status, ManaTapResult::Done);
    EXPECT_TRUE(checked.extraCost);
}

TEST_F(TapsManaBonusTest, RiderThatCannotRunIsReportedToThePlayers)
{
    // A rider the resolver cannot run is either refused up front or reported; it is never dropped quietly while the
    // bonus mana is added.
    startGame();
    put(players[0], "Test BadGremlin");
    Server_Card *land = put(players[0], "Test Mountain");
    GameEventStorage ges;
    const Tapped result = tap(players[0], land, ges);
    const bool refused = result.code != Response::RespOk;
    const bool reported = !noticesOf(ges, Event_GameLogNotice::RESOLVE_REFUSED).isEmpty();
    if (refused) {
        EXPECT_EQ(pool(players[0], "r"), 0);
        EXPECT_FALSE(noticesOf(ges, Event_GameLogNotice::MANA_REFUSED).isEmpty());
    } else {
        EXPECT_TRUE(reported);
    }
}

TEST_F(TapsManaBonusTest, ManaAddedValidSaReadsAsAManaBonus)
{
    const rules::CardScript sun = rules::CardScript::parse(QString::fromLatin1(kScripts[9][1]));
    ASSERT_FALSE(sun.faces.isEmpty());
    const QList<rules::ManaBonus> bonuses = rules::manaBonuses(sun.faces[0]);
    ASSERT_EQ(bonuses.size(), 1);
    EXPECT_TRUE(bonuses[0].unsupported.isEmpty());
    EXPECT_TRUE(bonuses[0].producedChosen);
    EXPECT_TRUE(bonuses[0].activatorYou);
    const rules::FaceSupport support = rules::checkSupport(sun.faces[0]);
    EXPECT_TRUE(support.vetoReasons.isEmpty());
}

TEST_F(TapsManaBonusTest, ManaAddedNonManaAbilityTwinStaysRefused)
{
    const rules::CardScript twin = rules::CardScript::parse(
        QStringLiteral("Name:Test Twin\nManaCost:6\nTypes:Artifact\n"
                       "T:Mode$ ManaAdded | ValidSource$ Land | ValidSA$ SpellAbility.!ManaAbility | "
                       "Produced$ ChosenColor | Player$ You | Execute$ TrigMana | Static$ True | Secondary$ True\n"
                       "SVar:TrigMana:DB$ Mana | Produced$ Chosen | Amount$ 1\n"));
    ASSERT_FALSE(twin.faces.isEmpty());
    const QList<rules::ManaBonus> bonuses = rules::manaBonuses(twin.faces[0]);
    ASSERT_EQ(bonuses.size(), 1);
    EXPECT_FALSE(bonuses[0].unsupported.isEmpty());
}

TEST_F(TapsManaBonusTest, ManaAddedNonStaticNonManaTriggerIsNotABonus)
{
    // Caged Sun's second trigger: a real trigger for non-mana abilities, it must not veto taps.
    const rules::CardScript sun = rules::CardScript::parse(QStringLiteral(
        "Name:Test Sun2\nManaCost:6\nTypes:Artifact\n"
        "T:Mode$ ManaAdded | ValidSource$ Land | ValidSA$ SpellAbility.ManaAbility | Produced$ ChosenColor | "
        "Player$ You | Execute$ TrigMana | Static$ True\n"
        "T:Mode$ ManaAdded | ValidSource$ Land | ValidSA$ SpellAbility.!ManaAbility | Produced$ ChosenColor | "
        "Player$ You | Execute$ TrigMana | Secondary$ True\n"
        "SVar:TrigMana:DB$ Mana | Produced$ Chosen | Amount$ 1\n"));
    ASSERT_FALSE(sun.faces.isEmpty());
    const QList<rules::ManaBonus> bonuses = rules::manaBonuses(sun.faces[0]);
    ASSERT_EQ(bonuses.size(), 1);
    EXPECT_TRUE(bonuses[0].unsupported.isEmpty());
    EXPECT_TRUE(bonuses[0].manaAdded);
}

TEST_F(TapsManaBonusTest, ManaAddedWithoutValidSaStaysRefused)
{
    const rules::CardScript bare = rules::CardScript::parse(
        QStringLiteral("Name:Test Bare\nManaCost:6\nTypes:Artifact\n"
                       "T:Mode$ ManaAdded | ValidSource$ Land | Produced$ ChosenColor | Player$ You | "
                       "Execute$ TrigMana | Static$ True\n"
                       "SVar:TrigMana:DB$ Mana | Produced$ Chosen | Amount$ 1\n"));
    ASSERT_FALSE(bare.faces.isEmpty());
    const QList<rules::ManaBonus> bonuses = rules::manaBonuses(bare.faces[0]);
    ASSERT_EQ(bonuses.size(), 1);
    EXPECT_FALSE(bonuses[0].unsupported.isEmpty());
}

TEST_F(TapsManaBonusTest, ManaAddedBonusMatchesChosenColourOfYourLand)
{
    startGame();
    Server_Card *sun = put(players[0], "Test Sun");
    ASSERT_NE(sun, nullptr);
    sun->setChosenColor(QStringLiteral("Red"));
    Server_Card *land = put(players[0], "Test Mountain");
    GameEventStorage ges;
    ASSERT_EQ(tap(players[0], land, ges).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "r"), 2) << "a land tapped for the chosen colour adds one extra";
}

TEST_F(TapsManaBonusTest, ManaAddedBonusSkipsOtherColourAndOpponentLand)
{
    startGame();
    Server_Card *sun = put(players[0], "Test Sun");
    ASSERT_NE(sun, nullptr);
    sun->setChosenColor(QStringLiteral("Green"));
    Server_Card *land = put(players[0], "Test Mountain");
    GameEventStorage ges;
    ASSERT_EQ(tap(players[0], land, ges).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "r"), 1) << "another colour adds nothing";
    sun->setChosenColor(QStringLiteral("Red"));
    Server_Card *theirs = put(players[1], "Test Mountain");
    GameEventStorage other;
    ASSERT_EQ(tap(players[1], theirs, other).code, Response::RespOk);
    EXPECT_EQ(pool(players[1], "r"), 1) << "Player$ You: the opponent's land adds nothing";
    EXPECT_EQ(pool(players[0], "r"), 1);
}

} // namespace
