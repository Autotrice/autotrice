/** @file enchanted_player_spec_test.cpp
 *  @brief PLAYER-SUBJECTS S3 (player-spec-enchanted): the player-valued Defined$ forms an Aura/Curse/Equipment names
 *         through its own attachment (defined_resolver.cpp's resolvePlayers): `EnchantedPlayer` (a Curse's own
 *         enchantedPlayerId, PR #665), `EnchantedController`/`EnchantedOwner` (the host permanent an Aura is
 *         attached to) and the symmetric `EquippedController`/`EquippedOwner` for Equipment. Unattached names
 *         nobody rather than refusing. Scripts are made-up cards.
 *  @ingroup Tests
 */

#include "game/defined_resolver.h"
#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/player_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>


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

const char *kAura = "Name:Test Aura\nManaCost:1 W\nTypes:Enchantment Aura\nK:Enchant:Creature\n";
const char *kCurse = "Name:Test Curse\nManaCost:1 B\nTypes:Enchantment Aura Curse\nK:Enchant:Player\n";
const char *kBlade = "Name:Test Blade\nManaCost:1\nTypes:Artifact Equipment\nK:Equip:2\n";
const char *kBear = "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n";

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Aura", "Test Curse", "Test Blade", "Test Bear"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

QList<int> idsOf(const QList<Server_Player *> &list)
{
    QList<int> result;
    for (const Server_Player *p : list) {
        result.append(p->getPlayerId());
    }
    return result;
}

class EnchantedPlayerSpecTest : public ::testing::Test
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
        server.library.addScript("aura", kAura);
        server.library.addScript("curse", kCurse);
        server.library.addScript("blade", kBlade);
        server.library.addScript("bear", kBear);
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

    static Server_CardZone *zone(Server_Player *p, const char *name)
    {
        return p->getZones().value(name);
    }

    /// Moves the first card called @p name from @p player's library straight to the battlefield.
    static Server_Card *put(Server_Player *player, const QString &name)
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        Server_CardZone *table = zone(player, ZoneNames::TABLE);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                const QList<Server_Card *> before = table->getCards();
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, table, 0, 0), Response::RespOk);
                for (Server_Card *moved : table->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }
};

TEST_F(EnchantedPlayerSpecTest, ReadsEveryNewFormTheServerKnows)
{
    using rules::PlayerSpec;
    using Kind = PlayerSpec::Kind;
    EXPECT_EQ(PlayerSpec::parse("EnchantedPlayer").kind, Kind::EnchantedPlayer);
    EXPECT_EQ(PlayerSpec::parse("EnchantedController").kind, Kind::EnchantedController);
    EXPECT_EQ(PlayerSpec::parse("EnchantedOwner").kind, Kind::EnchantedOwner);
    EXPECT_EQ(PlayerSpec::parse("EquippedController").kind, Kind::EquippedController);
    EXPECT_EQ(PlayerSpec::parse("EquippedOwner").kind, Kind::EquippedOwner);
}

TEST_F(EnchantedPlayerSpecTest, DealDamageAcceptsEveryNewFormWithoutAnyTriggerScope)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    for (const char *form :
        {"EnchantedPlayer", "EnchantedController", "EnchantedOwner", "EquippedController", "EquippedOwner"}) {
        const QString line = QStringLiteral("DB$ DealDamage | Defined$ %1 | NumDmg$ 1").arg(form);
        EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse(line)).isEmpty()) << form;
    }
}

TEST_F(EnchantedPlayerSpecTest, EnchantedPlayerReadsTheCursesOwnFieldDirectly)
{
    startGame();
    Server_Card *curse = put(players[0], "Test Curse");
    EffectPlanContext ctx;
    ctx.game = game;
    ctx.caster = players[0];
    ctx.players = {players[0], players[1]};
    ctx.sourcePermanent = curse;
    QList<Server_Player *> out;
    // Before AttachToPlayerEffect sets it (W14-CURSE-ATTACH), the Curse names nobody, not a refusal.
    EXPECT_TRUE(definedresolver::resolvePlayers(rules::PlayerSpec::parse("EnchantedPlayer"), ctx, out).isEmpty());
    EXPECT_TRUE(out.isEmpty());
    curse->setEnchantedPlayerId(players[1]->getPlayerId());
    EXPECT_TRUE(definedresolver::resolvePlayers(rules::PlayerSpec::parse("EnchantedPlayer"), ctx, out).isEmpty());
    EXPECT_EQ(idsOf(out), QList<int>{players[1]->getPlayerId()});
}

TEST_F(EnchantedPlayerSpecTest, EnchantedControllerAndOwnerReadTheHostPermanentSeparately)
{
    startGame();
    Server_Card *aura = put(players[0], "Test Aura");
    Server_Card *bear = put(players[1], "Test Bear"); // controlled by B
    EffectPlanContext ctx;
    ctx.game = game;
    ctx.caster = players[0];
    ctx.players = {players[0], players[1]};
    ctx.sourcePermanent = aura;
    QList<Server_Player *> out;
    // Unattached: names nobody (never "every opponent").
    EXPECT_TRUE(definedresolver::resolvePlayers(rules::PlayerSpec::parse("EnchantedController"), ctx, out).isEmpty());
    EXPECT_TRUE(out.isEmpty());
    aura->setParentCard(bear);
    EXPECT_TRUE(definedresolver::resolvePlayers(rules::PlayerSpec::parse("EnchantedController"), ctx, out).isEmpty());
    EXPECT_EQ(idsOf(out), QList<int>{players[1]->getPlayerId()}); // B controls the bear
    // A stolen bear still controlled by B but owned by A (an "Owner: A" annotation): controller and owner differ.
    bear->setAnnotation("Owner: A");
    out.clear();
    EXPECT_TRUE(definedresolver::resolvePlayers(rules::PlayerSpec::parse("EnchantedOwner"), ctx, out).isEmpty());
    EXPECT_EQ(idsOf(out), QList<int>{players[0]->getPlayerId()}); // A owns it
}

TEST_F(EnchantedPlayerSpecTest, EquippedControllerAndOwnerAreSymmetricWithEnchanted)
{
    startGame();
    Server_Card *blade = put(players[0], "Test Blade");
    Server_Card *bear = put(players[1], "Test Bear");
    bear->setAnnotation("Owner: A");
    blade->setParentCard(bear);
    EffectPlanContext ctx;
    ctx.game = game;
    ctx.caster = players[0];
    ctx.players = {players[0], players[1]};
    ctx.sourcePermanent = blade;
    QList<Server_Player *> controller;
    QList<Server_Player *> owner;
    EXPECT_TRUE(
        definedresolver::resolvePlayers(rules::PlayerSpec::parse("EquippedController"), ctx, controller).isEmpty());
    EXPECT_TRUE(definedresolver::resolvePlayers(rules::PlayerSpec::parse("EquippedOwner"), ctx, owner).isEmpty());
    EXPECT_EQ(idsOf(controller), QList<int>{players[1]->getPlayerId()}); // B controls the bear
    EXPECT_EQ(idsOf(owner), QList<int>{players[0]->getPlayerId()});      // A owns it
}

TEST_F(EnchantedPlayerSpecTest, WithNoSourcePermanentEveryNewFormNamesNobody)
{
    startGame();
    EffectPlanContext ctx;
    ctx.game = game;
    ctx.caster = players[0];
    ctx.players = {players[0], players[1]};
    for (const char *form :
        {"EnchantedPlayer", "EnchantedController", "EnchantedOwner", "EquippedController", "EquippedOwner"}) {
        QList<Server_Player *> out;
        EXPECT_TRUE(definedresolver::resolvePlayers(rules::PlayerSpec::parse(form), ctx, out).isEmpty()) << form;
        EXPECT_TRUE(out.isEmpty()) << form;
    }
}

} // namespace
