/** @file may_play_free_test.cpp
 *  @brief MAYPLAY-FREE: a card cast through a permanent's `MayPlayWithoutManaCost$ True` static is priced at no mana;
 *         one cast through a plain MayPlay static, or with no static, keeps its mana cost. Made-up cards.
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
    bool hasLibrary = true;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return hasLibrary ? &library : nullptr;
    }
};

const char *kScripts[][2] = {
    {"filler", "Name:Test Filler\nManaCost:0\nTypes:Artifact\n"},
    {"bear", "Name:Test Bear\nManaCost:2 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"lifebolt", "Name:Test Life Bolt\nManaCost:1 R\nTypes:Sorcery\n"
                 "A:SP$ LoseLife | Cost$ 1 R PayLife<2> | Defined$ Opponent | LifeAmount$ 1\n"},
    {"freecaster",
     "Name:Test Free Caster\nManaCost:1\nTypes:Creature Wizard\nPT:1/1\n"
     "S:Mode$ Continuous | Affected$ Card.nonLand+YouOwn | MayPlay$ True | MayPlayWithoutManaCost$ True | "
     "EffectZone$ Battlefield | AffectedZone$ Graveyard\n"},
    {"condcaster",
     "Name:Test Cond Free Caster\nManaCost:1\nTypes:Creature Wizard\nPT:1/1\n"
     "S:Mode$ Continuous | Affected$ Card.nonLand+YouOwn | MayPlay$ True | MayPlayWithoutManaCost$ True | "
     "EffectZone$ Battlefield | AffectedZone$ Graveyard | IsPresent$ Artifact.YouCtrl\n"},
    {"libcaster",
     "Name:Test Lib Free Caster\nManaCost:1\nTypes:Creature Wizard\nPT:1/1\n"
     "S:Mode$ Continuous | Affected$ Card.TopLibrary+nonLand+YouOwn | MayPlay$ True | MayPlayWithoutManaCost$ True | "
     "EffectZone$ Battlefield | AffectedZone$ Library\n"},
    {"paidcaster", "Name:Test Paid Caster\nManaCost:1\nTypes:Creature Wizard\nPT:1/1\n"
                   "S:Mode$ Continuous | Affected$ Card.nonLand+YouOwn | MayPlay$ True | EffectZone$ Battlefield | "
                   "AffectedZone$ Exile\n"},
    {"island", "Name:Test Island\nTypes:Basic Land Island\nA:AB$ Mana | Cost$ T | Produced$ U\n"},
    {"altcaster",
     "Name:Test Alt Caster\nManaCost:2\nTypes:Creature Wizard\nPT:1/1\n"
     "S:Mode$ Continuous | Affected$ Card.nonLand+YouOwn | MayPlay$ True | MayPlayAltManaCost$ 1 U | "
     "EffectZone$ Battlefield | AffectedZone$ Graveyard\n"},
    {"nonmanaaltcaster",
     "Name:Test Life Alt Caster\nManaCost:2\nTypes:Creature Wizard\nPT:1/1\n"
     "S:Mode$ Continuous | Affected$ Card.nonLand+YouOwn | MayPlay$ True | MayPlayAltManaCost$ PayLife<2> | "
     "EffectZone$ Battlefield | AffectedZone$ Graveyard\n"},
    {"flashbear", "Name:Test Flash Bear\nManaCost:2 G\nTypes:Creature Bear\nPT:2/2\nK:Flashback:4 G\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Life Bolt", "Test Free Caster", "Test Cond Free Caster",
                             "Test Lib Free Caster", "Test Paid Caster"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Filler", "main");
    }
    for (const char *name : {"Test Island", "Test Island", "Test Alt Caster", "Test Life Alt Caster",
                             "Test Flash Bear"}) {
        deck.addCard(name, "main");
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
} // namespace
// namespace end

class MayPlayFreeTest : public ActivateAbilityTest
{
protected:
    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    Server_Card *placeCard(const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(players[0], from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(players[0], to)->getCards();
                    CardToMove m;
                    m.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(players[0]->moveCard(ges, zone(players[0], from), {&m}, zone(players[0], to), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(players[0], to)->getCards()) {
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

    Server_Card *toZone(Server_Card *card, const char *from, const char *to)
    {
        const QList<Server_Card *> before = zone(players[0], to)->getCards();
        CardToMove m;
        m.set_card_id(card->getId());
        GameEventStorage ges;
        EXPECT_EQ(players[0]->moveCard(ges, zone(players[0], from), {&m}, zone(players[0], to), 0, 0),
                  Response::RespOk);
        for (Server_Card *moved : zone(players[0], to)->getCards()) {
            if (!before.contains(moved)) {
                return moved;
            }
        }
        return nullptr;
    }

    Server_Card *toStack(Server_Card *card, const char *from)
    {
        return toZone(card, from, ZoneNames::STACK);
    }

    Response_PayCost paySpell(Server_Card *spell, bool isPreview, const QList<const Server_Card *> &sources = {})
    {
        if (!isPreview) {
            game->setActivePhase(3); // first main phase: non-preview PayCost checks sorcery timing
        }
        Command_PayCost pay;
        pay.set_card_id(spell->getId());
        pay.set_preview(isPreview);
        for (const Server_Card *src : sources) {
            auto *s = pay.add_sources();
            s->set_card_id(src->getId());
            s->set_ability_index(0);
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->cmdPayCost(pay, rc, ges), Response::RespOk);
        auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension());
        return re ? *re : Response_PayCost();
    }

    Response_PayCost preview(Server_Card *spell)
    {
        return paySpell(spell, true);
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
};

TEST_F(MayPlayFreeTest, GraveyardCastThroughAFreeStaticIsNotCharged)
{
    startGame();
    Server_Card *caster = placeCard(QStringLiteral("Test Free Caster"), ZoneNames::TABLE);
    Server_Card *bear = placeCard(QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    ASSERT_NE(bear, nullptr);
    Server_Card *spell = toStack(bear, ZoneNames::GRAVE);
    const Response_PayCost rePreview = preview(spell);
    EXPECT_TRUE(hasIssue(rePreview, "without paying its mana cost"));
    EXPECT_EQ(rePreview.cost(), "0");

    // Paying with an empty mana pool succeeds and undo restores cleanly.
    const Response_PayCost rePaid = paySpell(spell, false);
    EXPECT_TRUE(rePaid.paid());
    EXPECT_EQ(rePaid.cost(), "0");
    GameEventStorage undoGes;
    EXPECT_EQ(undoMana(players[0], undoGes), Response::RespOk);

    // Phased-out static host no longer waives mana cost.
    caster->setPhasedOut(true);
    EXPECT_EQ(preview(spell).cost(), "2 G");
    caster->setPhasedOut(false);
    EXPECT_EQ(preview(spell).cost(), "0");

    // Static host leaving the battlefield removes the free cast.
    toZone(caster, ZoneNames::TABLE, ZoneNames::GRAVE);
    EXPECT_EQ(preview(spell).cost(), "2 G");
}

TEST_F(MayPlayFreeTest, FreeCastKeepsNonManaAdditionalCosts)
{
    startGame();
    placeCard(QStringLiteral("Test Free Caster"), ZoneNames::TABLE);
    Server_Card *bolt = placeCard(QStringLiteral("Test Life Bolt"), ZoneNames::GRAVE);
    ASSERT_NE(bolt, nullptr);
    Server_Card *spell = toStack(bolt, ZoneNames::GRAVE);
    const Response_PayCost rePreview = preview(spell);
    EXPECT_TRUE(hasIssue(rePreview, "without paying its mana cost"));
    EXPECT_NE(rePreview.cost(), "0");
    EXPECT_EQ(rePreview.cost(), "PayLife<2>");
    const int lifeBefore = life(players[0]);
    const Response_PayCost rePaid = paySpell(spell, false);
    EXPECT_TRUE(rePaid.paid());
    EXPECT_EQ(life(players[0]), lifeBefore - 2);
}

TEST_F(MayPlayFreeTest, ConditionalAndLibraryRevealRequirementsAreEnforced)
{
    startGame();
    placeCard(QStringLiteral("Test Cond Free Caster"), ZoneNames::TABLE);
    Server_Card *bear = placeCard(QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    ASSERT_NE(bear, nullptr);
    Server_Card *spell = toStack(bear, ZoneNames::GRAVE);
    EXPECT_EQ(preview(spell).cost(), "2 G") << "IsPresent$ Artifact.YouCtrl not met yet";
    placeCard(QStringLiteral("Test Filler"), ZoneNames::TABLE);
    EXPECT_EQ(preview(spell).cost(), "0");

    placeCard(QStringLiteral("Test Lib Free Caster"), ZoneNames::TABLE);
    Server_Card *fromLib = placeCard(QStringLiteral("Test Life Bolt"), ZoneNames::STACK);
    ASSERT_NE(fromLib, nullptr);
    EXPECT_EQ(preview(fromLib).cost(), "1 R PayLife<2>") << "unrevealed library top cannot cast free";
    zone(players[0], ZoneNames::DECK)->setAlwaysRevealTopCard(true);
    EXPECT_EQ(preview(fromLib).cost(), "PayLife<2>");
}

TEST_F(MayPlayFreeTest, AStaticWithoutTheWaiverStillCharges)
{
    startGame();
    placeCard(QStringLiteral("Test Paid Caster"), ZoneNames::TABLE);
    Server_Card *bear = placeCard(QStringLiteral("Test Bear"), ZoneNames::EXILE);
    ASSERT_NE(bear, nullptr);
    const Response_PayCost re = preview(toStack(bear, ZoneNames::EXILE));
    EXPECT_FALSE(hasIssue(re, "without paying"));
    EXPECT_EQ(re.cost(), "2 G");
}

TEST_F(MayPlayFreeTest, TheWrongZoneOrNoHostCharges)
{
    startGame();
    Server_Card *bear = placeCard(QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    ASSERT_NE(bear, nullptr);
    EXPECT_EQ(preview(toStack(bear, ZoneNames::GRAVE)).cost(), "2 G"); // no free host on the battlefield
}

TEST_F(MayPlayFreeTest, MayPlayAltManaCostSwapsManaPreservesNonManaAndUndoes)
{
    startGame();
    game->setActivePhase(3); // enter the main phase first: a later phase change would empty the pool
    Server_Card *altHost = placeCard(QStringLiteral("Test Alt Caster"), ZoneNames::TABLE);
    ASSERT_NE(altHost, nullptr);
    Server_Card *island1 = placeCard(QStringLiteral("Test Island"), ZoneNames::TABLE);
    Server_Card *island2 = placeCard(QStringLiteral("Test Island"), ZoneNames::TABLE);
    ASSERT_NE(island1, nullptr);
    ASSERT_NE(island2, nullptr);

    // 1) Plain mana cost swap: Bear (2 G) cast from graveyard is priced as 1 U, paid with pool + land, and undone.
    Server_Card *bear = placeCard(QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    ASSERT_NE(bear, nullptr);
    Server_Card *bearSpell = toStack(bear, ZoneNames::GRAVE);
    const Response_PayCost altPreview = preview(bearSpell);
    EXPECT_TRUE(hasIssue(altPreview, "cast for the alternative mana cost 1 U"));
    EXPECT_EQ(altPreview.cost(), "1 U");

    GameEventStorage tapGes;
    ASSERT_EQ(tap(players[0], island1, tapGes).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "u"), 1);

    const Response_PayCost altPaid = paySpell(bearSpell, false, {island2});
    EXPECT_TRUE(altPaid.paid());
    EXPECT_EQ(altPaid.cost(), "1 U");
    EXPECT_TRUE(island2->getTapped());
    EXPECT_EQ(totalPool(players[0]), 0);

    GameEventStorage undoGes;
    EXPECT_EQ(undoMana(players[0], undoGes), Response::RespOk);
    EXPECT_FALSE(island2->getTapped());
    EXPECT_EQ(pool(players[0], "u"), 1);

    // 2) Additional non-mana cost (PayLife<2>) stays alongside swapped 1 U mana cost.
    Server_Card *bolt = placeCard(QStringLiteral("Test Life Bolt"), ZoneNames::GRAVE);
    ASSERT_NE(bolt, nullptr);
    Server_Card *boltSpell = toStack(bolt, ZoneNames::GRAVE);
    const Response_PayCost boltPreview = preview(boltSpell);
    EXPECT_TRUE(hasIssue(boltPreview, "cast for the alternative mana cost 1 U"));
    EXPECT_EQ(boltPreview.cost(), "1 U PayLife<2>");

    // 3) Flashback takes precedence without emitting the stale altMana issue.
    Server_Card *flashBear = placeCard(QStringLiteral("Test Flash Bear"), ZoneNames::GRAVE);
    ASSERT_NE(flashBear, nullptr);
    Server_Card *flashSpell = toStack(flashBear, ZoneNames::GRAVE);
    const Response_PayCost flashPreview = preview(flashSpell);
    EXPECT_TRUE(hasIssue(flashPreview, "Flashback cost"));
    EXPECT_FALSE(hasIssue(flashPreview, "cast for the alternative mana cost"));
    EXPECT_EQ(flashPreview.cost(), "4 G");

    // 4) Phased-out host reverts to printed cost; Free host overrides AltManaCost; non-mana AltManaCost stays un-swapped.
    altHost->setPhasedOut(true);
    EXPECT_EQ(preview(bearSpell).cost(), "2 G");
    altHost->setPhasedOut(false);
    EXPECT_EQ(preview(bearSpell).cost(), "1 U");

    Server_Card *freeHost = placeCard(QStringLiteral("Test Free Caster"), ZoneNames::TABLE);
    ASSERT_NE(freeHost, nullptr);
    const Response_PayCost freePreview = preview(bearSpell);
    EXPECT_TRUE(hasIssue(freePreview, "without paying its mana cost"));
    EXPECT_FALSE(hasIssue(freePreview, "cast for the alternative mana cost"));
    EXPECT_EQ(freePreview.cost(), "0");

    // Remove both hosts and check non-mana MayPlayAltManaCost$ PayLife<2> falls back to printed mana cost.
    toZone(freeHost, ZoneNames::TABLE, ZoneNames::GRAVE);
    toZone(altHost, ZoneNames::TABLE, ZoneNames::GRAVE);
    Server_Card *lifeHost = placeCard(QStringLiteral("Test Life Alt Caster"), ZoneNames::TABLE);
    ASSERT_NE(lifeHost, nullptr);
    const Response_PayCost fallbackPreview = preview(bearSpell);
    EXPECT_FALSE(hasIssue(fallbackPreview, "cast for the alternative mana cost"));
    EXPECT_EQ(fallbackPreview.cost(), "2 G");
}

int main(int argc, char **argv)
{
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
