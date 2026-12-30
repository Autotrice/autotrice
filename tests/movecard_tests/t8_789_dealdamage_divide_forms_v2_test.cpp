/** @file t8_789_dealdamage_divide_forms_v2_test.cpp
 *  @brief T8-789: `DivideEvenly$ RoundedDown` (Fireball) and `RelativeTarget$ True` with `DamageSource$ Valid`
 *         (Aura Barbs), played from the real Forge scripts.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_query_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/response_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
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

QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

const char *kRealScripts[][2] = {
    {"f/fireball.txt", "fireball"},
    {"a/aura_barbs.txt", "barbs"},
};

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"golem", "Name:Test Golem\nManaCost:4\nTypes:Creature Golem\nPT:4/4\n"},
    {"idol", "Name:Test Idol\nManaCost:2\nTypes:Enchantment\n"},
    {"aura", "Name:Test Aura\nManaCost:W\nTypes:Enchantment Aura\nK:Enchant:Creature\n"},
    {"leech", "Name:Test Leech\nManaCost:2 B\nTypes:Enchantment\nK:Lifelink\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Fireball", "main");
    deck.addCard("Aura Barbs", "main");
    deck.addCard("Test Leech", "main");
    for (int i = 0; i < 3; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Golem", "main");
        deck.addCard("Test Idol", "main");
        deck.addCard("Test Aura", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DivideFormsTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        for (const auto &script : kRealScripts) {
            const QString text = realScript(QString::fromLatin1(script[0]));
            if (!text.isEmpty()) {
                server.library.addScript(script[1], text);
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
        keepAllOpeningHands(game);
    }

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_ArrowTarget *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        if (const auto *card = dynamic_cast<Server_Card *>(target)) {
            cmd.set_target_player_id(card->getZone()->getPlayer()->getPlayerId());
            cmd.set_target_zone(card->getZone()->getName().toStdString());
            cmd.set_target_card_id(card->getId());
        } else {
            cmd.set_target_player_id(dynamic_cast<Server_Player *>(target)->getPlayerId());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static int count(Server_Player *player, const char *zone, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(zone)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode divide(Server_Player *player, unsigned promptId, std::initializer_list<int> amounts)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (int a : amounts) {
            cmd.add_amount(a);
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }

    static QString refusalOf(const GameEventStorage &ges)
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

    /// The cost the spell would be paid at right now (preview, nothing is spent).
    static QString previewCost(Server_Player *player, const Server_Card *spell)
    {
        Command_PayCost cmd;
        cmd.set_card_id(spell->getId());
        cmd.set_preview(true);
        ResponseContainer rc(0);
        GameEventStorage ges;
        if (player->cmdPayCost(cmd, rc, ges) != Response::RespOk) {
            return QStringLiteral("<refused>");
        }
        const auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension());
        return re ? QString::fromStdString(re->cost()) : QStringLiteral("<none>");
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

QStringList linkReasons(const char *line)
{
    return rules::checkAbilityLink(rules::ScriptAbility::parse(QString::fromLatin1(line)));
}

QStringList cardReasons(const char *file)
{
    QStringList reasons;
    const auto script = rules::CardScript::parse(realScript(QString::fromLatin1(file)));
    for (const auto &face : script.faces) {
        const auto support = rules::checkSupport(face);
        reasons += support.vetoReasons;
        for (const auto &ability : support.abilities) {
            reasons += ability.reasons;
        }
    }
    return reasons;
}

} // namespace

#define NEED_SCRIPTS()                                                                                                 \
    if (realScript("f/fireball.txt").isEmpty()) {                                                                      \
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";                                                                   \
    }

TEST_F(DivideFormsTest, RealCardsPassTheSupportCheck)
{
    NEED_SCRIPTS();
    EXPECT_EQ(cardReasons("f/fireball.txt"), QStringList{});
    EXPECT_EQ(cardReasons("a/aura_barbs.txt"), QStringList{});
}

TEST_F(DivideFormsTest, OtherDivideEvenlyFormsStayRefused)
{
    const QString reason = "param:DealDamage.DivideEvenly";
    EXPECT_FALSE(
        linkReasons("SP$ DealDamage | ValidTgts$ Any | NumDmg$ 4 | DivideEvenly$ RoundedDown").contains(reason));
    EXPECT_TRUE(linkReasons("SP$ DealDamage | ValidTgts$ Any | NumDmg$ 4 | DivideEvenly$ RoundedUp").contains(reason));
    EXPECT_TRUE(linkReasons("SP$ DealDamage | Defined$ You | NumDmg$ 4 | DivideEvenly$ RoundedDown").contains(reason));
    EXPECT_TRUE(linkReasons("SP$ DealDamage | ValidTgts$ Any | NumDmg$ 4 | DividedAsYouChoose$ 4 | "
                            "DivideEvenly$ RoundedDown")
                    .contains(reason));
}

TEST_F(DivideFormsTest, OtherRelativeTargetFormsStayRefused)
{
    const QString reason = "param:DealDamage.RelativeTarget";
    const char *good = "SP$ DealDamage | NumDmg$ 2 | DamageSource$ Valid Enchantment | Defined$ CardController | "
                       "RelativeTarget$ True";
    EXPECT_EQ(linkReasons(good), QStringList{});
    for (const char *bad : {
             "SP$ DealDamage | NumDmg$ 2 | Defined$ CardController | RelativeTarget$ True",
             "SP$ DealDamage | NumDmg$ 2 | DamageSource$ Self | Defined$ CardController | RelativeTarget$ True",
             "SP$ DealDamage | NumDmg$ 2 | DamageSource$ Valid Enchantment | Defined$ You | RelativeTarget$ True",
             "SP$ DealDamage | NumDmg$ X | DamageSource$ Valid Enchantment | Defined$ CardController | "
             "RelativeTarget$ True",
             "SP$ DealDamage | NumDmg$ 2 | DamageSource$ Valid Enchantment | Defined$ CardController | "
             "RelativeTarget$ True | RememberDamaged$ True",
             "SP$ DealDamage | NumDmg$ 2 | ValidTgts$ Creature | DamageSource$ Valid Enchantment | "
             "Defined$ CardController | RelativeTarget$ True",
         }) {
        EXPECT_TRUE(linkReasons(bad).contains(reason)) << bad;
    }
    // Without RelativeTarget$ a `Valid` damage source is still not read.
    EXPECT_TRUE(linkReasons("SP$ DealDamage | NumDmg$ 2 | DamageSource$ Valid Enchantment | Defined$ You")
                    .contains("param:DealDamage.DamageSource"));
}

TEST_F(DivideFormsTest, FireballDividesEvenlyRoundedDownThenUndo)
{
    NEED_SCRIPTS();
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *golem = put(players[2], "Test Golem", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Fireball", ZoneNames::STACK);
    spell->setXPaid(8); // 8 among three: 2 each, the rest is lost
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, golem), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(game->getPendingResolve(), nullptr); // nothing to choose
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_EQ(golem->getDamage(), 2);
    EXPECT_EQ(life(players[1]), 38);
    EXPECT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(golem->getDamage(), 0);
    EXPECT_EQ(life(players[1]), 40);
}

TEST_F(DivideFormsTest, FireballDividesAmongTheTargetsStillLegal)
{
    NEED_SCRIPTS();
    startGame();
    Server_Card *golem = put(players[2], "Test Golem", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Fireball", ZoneNames::STACK);
    spell->setXPaid(6);
    ASSERT_EQ(arrow(players[0], spell, golem), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    CardToMove move;
    move.set_card_id(bear->getId());
    GameEventStorage moved;
    ASSERT_EQ(players[1]->moveCard(moved, players[1]->getZones().value(ZoneNames::TABLE), {&move},
                                   players[1]->getZones().value(ZoneNames::GRAVE), 0, 0),
              Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(golem->getDamage(), 3);
    EXPECT_EQ(life(players[1]), 37);
}

TEST_F(DivideFormsTest, FireballWithLessDamageThanTargetsDealsNone)
{
    NEED_SCRIPTS();
    startGame();
    Server_Card *golem = put(players[2], "Test Golem", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Fireball", ZoneNames::STACK);
    spell->setXPaid(1);
    ASSERT_EQ(arrow(players[0], spell, golem), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(golem->getDamage(), 0);
    EXPECT_EQ(life(players[1]), 40);
}

TEST_F(DivideFormsTest, FireballWithNoTargetsResolves)
{
    NEED_SCRIPTS();
    startGame();
    Server_Card *spell = put(players[0], "Fireball", ZoneNames::STACK);
    spell->setXPaid(3);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[0]), 40);
    EXPECT_EQ(life(players[1]), 40);
}

TEST_F(DivideFormsTest, AuraBarbsEachSourceDamagesItsOwnRelativesThenUndo)
{
    NEED_SCRIPTS();
    startGame();
    Server_Card *golem = put(players[2], "Test Golem", ZoneNames::TABLE);
    Server_Card *bear = put(players[2], "Test Bear", ZoneNames::TABLE);
    put(players[0], "Test Idol", ZoneNames::TABLE);
    put(players[0], "Test Idol", ZoneNames::TABLE);
    Server_Card *onGolem = put(players[1], "Test Aura", ZoneNames::TABLE);
    Server_Card *onBear = put(players[1], "Test Aura", ZoneNames::TABLE);
    onGolem->setParentCard(golem);
    onBear->setParentCard(bear);
    Server_Card *spell = put(players[0], "Aura Barbs", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[0]), 36); // two Idols
    EXPECT_EQ(life(players[1]), 36); // two Auras are enchantments too
    EXPECT_EQ(life(players[2]), 40); // controls no enchantment
    EXPECT_EQ(golem->getDamage(), 2);
    EXPECT_EQ(count(players[2], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[0]), 40);
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(golem->getDamage(), 0);
    EXPECT_EQ(count(players[2], ZoneNames::TABLE, "Test Bear"), 1);
}

TEST_F(DivideFormsTest, AuraBarbsAppliesTheLifelinkOfAnEnchantment)
{
    NEED_SCRIPTS();
    startGame();
    put(players[0], "Test Idol", ZoneNames::TABLE);
    put(players[1], "Test Leech", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Aura Barbs", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[0]), 38) << "the Idol dealt 2 to its controller";
    EXPECT_EQ(life(players[1]), 40) << "the Lifelink Leech dealt 2 to its controller and gained 2 back";
}

TEST_F(DivideFormsTest, FireballCostsOneMorePerTargetBeyondTheFirst)
{
    NEED_SCRIPTS();
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *golem = put(players[2], "Test Golem", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Fireball", ZoneNames::STACK);
    spell->setXPaid(4);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    const QString one = previewCost(players[0], spell);
    ASSERT_EQ(arrow(players[0], spell, golem), Response::RespOk);
    const QString two = previewCost(players[0], spell);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    const QString three = previewCost(players[0], spell);
    EXPECT_EQ(one, "X R");   // X is announced at payment, so the preview keeps it symbolic
    EXPECT_EQ(two, "1 X R"); // one extra generic for the second target
    EXPECT_EQ(three, "2 X R");
}

TEST_F(DivideFormsTest, FireballXFourAmongTwoTargetsDealsTwoEachWithoutAPromptThenUndo)
{
    NEED_SCRIPTS();
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *golem = put(players[2], "Test Golem", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Fireball", ZoneNames::STACK);
    spell->setXPaid(4);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, golem), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    // `DivideEvenly$ RoundedDown` is not a divide-as-you-choose: the split is fixed, so there is nothing to ask.
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1); // 2 damage kills the 2/2
    EXPECT_EQ(golem->getDamage(), 2);
    EXPECT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(golem->getDamage(), 0);
}

TEST_F(DivideFormsTest, FireballMaxTargetsIsPlayersPlusPermanents)
{
    NEED_SCRIPTS();
    startGame();
    Server_Card *spell = put(players[0], "Fireball", ZoneNames::STACK);
    auto maxTargets = [&]() {
        Command_QueryValidTargets cmd;
        cmd.set_card_id(spell->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->cmdQueryValidTargets(cmd, rc, ges), Response::RespOk);
        const auto *re = dynamic_cast<const Response_ValidTargets *>(rc.getResponseExtension());
        EXPECT_NE(re, nullptr);
        return re ? re->max_targets() : -1;
    };
    EXPECT_EQ(maxTargets(), 3); // three players, no permanents
    put(players[1], "Test Bear", ZoneNames::TABLE);
    EXPECT_EQ(maxTargets(), 4); // plus one permanent
}

TEST_F(DivideFormsTest, FireballRefusesMoreArrowsThanMaxTargets)
{
    NEED_SCRIPTS();
    startGame();
    Server_Card *spell = put(players[0], "Fireball", ZoneNames::STACK);
    Server_Card *inGrave = put(players[1], "Test Bear", ZoneNames::GRAVE);
    spell->setXPaid(3);
    ASSERT_EQ(arrow(players[0], spell, players[0]), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, players[2]), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, inGrave), Response::RespOk);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(life(players[0]), 40);
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(life(players[2]), 40);
}
