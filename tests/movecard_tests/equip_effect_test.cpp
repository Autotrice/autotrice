/** @file equip_effect_test.cpp
 *  @brief Tests for Equip and `AB$ Attach` through Command_ActivateAbility (ATT-S3): the ability goes on the
 *         stack, resolving it attaches the permanent to the chosen creature, undo restores the old host, and
 *         sorcery speed is only an advisory. Scripts are made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/server_arrow.h"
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

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/rules/attach_spec.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is defined by the grouped suite's main; this test only assigns it.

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

const char *kBear = "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n";
const char *kBlade =
    "Name:Test Blade\nManaCost:1\nTypes:Artifact Equipment\n"
    "S:Mode$ Continuous | Affected$ Creature.EquippedBy | AddPower$ 1 | Description$ Equipped creature gets +1/+0.\n"
    "K:Equip:2\n";
const char *kBanner =
    "Name:Test Banner\nManaCost:1\nTypes:Artifact Equipment\nK:Equip:3:Creature.YouCtrl+Legendary:legendary creature\n";
const char *kLocket =
    "Name:Test Locket\nManaCost:1\nTypes:Artifact\n"
    "A:AB$ Attach | Cost$ 1 | ValidTgts$ Creature.YouCtrl | SorcerySpeed$ True | SpellDescription$ Attach it.\n"
    "K:Equip:1\n";
const char *kPriceyBlade = "Name:Test Pricey Blade\nManaCost:1\nTypes:Artifact "
                           "Equipment\nK:Equip:2:Creature.YouCtrl:creature you control:ReduceCost$ Y:Test\n";

// CANTATTACH: Forge-syntax scripts for invented cards.
const char *kNaginata =
    "Name:Test Equipment Alpha\nManaCost:1\nTypes:Artifact Equipment\nK:Equip:2\n"
    "S:Mode$ CantAttach | ValidCard$ Card.Self | Target$ Creature.powerLT3 | Description$ CARDNAME can "
    "be attached only to a creature with power 3 or greater.\n"
    "S:Mode$ Continuous | AffectedDefined$ Equipped | Affected$ Creature | AddPower$ 3 | AddKeyword$ "
    "Trample | Description$ Equipped creature gets +3/+0 and has trample.\n";
const char *kBrawler =
    "Name:Test Creature Bravo\nManaCost:2 R\nTypes:Creature Goblin Warrior\nPT:2/2\nK:First Strike\n"
    "S:Mode$ CantAttach | ValidCard$ Card.Equipment | Target$ Card.Self | Description$ CARDNAME can't "
    "be equipped.\n";
const char *kHillGiant = "Name:Test Creature Charlie\nManaCost:3 R\nTypes:Creature Giant\nPT:3/3\n";

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Blade", "Test Banner", "Test Locket", "Test Pricey Blade", "Test Bear", "Test Bear",
                             "Test Equipment Alpha", "Test Creature Bravo", "Test Creature Charlie"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class EquipEffectTest : public ::testing::Test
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
        server.library.addScript("blade", kBlade);
        server.library.addScript("banner", kBanner);
        server.library.addScript("locket", kLocket);
        server.library.addScript("priceyblade", kPriceyBlade);
        server.library.addScript("bear", kBear);
        server.library.addScript("naginata", kNaginata);
        server.library.addScript("brawler", kBrawler);
        server.library.addScript("hillgiant", kHillGiant);
        server.library.addScript("forest", "Name:Forest\nTypes:Basic Land Forest\n");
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

    /// Moves the first card called @p name from the library to @p to and returns it.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *dest = player->getZones().value(to);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                const QList<Server_Card *> before = dest->getCards();
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, dest, 0, 0), Response::RespOk);
                for (Server_Card *moved : dest->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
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

    static Response::ResponseCode activate(Server_Player *player, Server_Card *card, int index, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(index);
        ResponseContainer rc(0);
        return player->cmdActivateAbility(cmd, rc, ges);
    }

    static Server_Card *stackTop(Server_Player *player)
    {
        const QList<Server_Card *> cards = zone(player, ZoneNames::STACK)->getCards();
        return cards.isEmpty() ? nullptr : cards.last();
    }

    static QStringList activationReasons(const GameEventStorage &ges)
    {
        QStringList reasons;
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::ABILITY_ACTIVATED) {
                reasons << QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return reasons;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static Server_CardZone *zone(Server_Player *p, const char *name)
    {
        return p->getZones().value(name);
    }

    const rules::CardFace &face(const QString &name) const
    {
        const auto lookup = server.library.find(name);
        EXPECT_TRUE(lookup);
        return lookup.script->faces[lookup.face];
    }
};

TEST_F(EquipEffectTest, EquipIsNumberedAfterTheAbilityLines)
{
    EXPECT_EQ(rules::AttachSpec::activatedAbilityCount(face("Test Blade")), 1);
    rules::ScriptAbility equip;
    ASSERT_TRUE(rules::AttachSpec::activatedAbility(face("Test Blade"), 0, equip));
    EXPECT_EQ(equip.api, QStringLiteral("Attach"));
    EXPECT_EQ(equip.param(QStringLiteral("Cost")), QStringLiteral("2"));
    EXPECT_EQ(equip.param(QStringLiteral("ValidTgts")), QStringLiteral("Creature.YouCtrl"));
    EXPECT_FALSE(rules::AttachSpec::activatedAbility(face("Test Blade"), 1, equip));
    // A card with an `A:` line numbers its Equip after it.
    EXPECT_EQ(rules::AttachSpec::activatedAbilityCount(face("Test Locket")), 2);
    ASSERT_TRUE(rules::AttachSpec::activatedAbility(face("Test Locket"), 1, equip));
    EXPECT_EQ(equip.param(QStringLiteral("Cost")), QStringLiteral("1"));
    ASSERT_TRUE(rules::AttachSpec::activatedAbility(face("Test Banner"), 0, equip));
    EXPECT_EQ(equip.param(QStringLiteral("ValidTgts")), QStringLiteral("Creature.YouCtrl+Legendary"));
}

TEST_F(EquipEffectTest, ActivatedAttachAndDbAttachAreSupported)
{
    EXPECT_TRUE(rules::checkAbilityLink(rules::ScriptAbility::parse(
                                            "AB$ Attach | Cost$ 2 | ValidTgts$ Creature.YouCtrl | SorcerySpeed$ True"))
                    .isEmpty());
    // ATTACH-NONSPELL: a `DB$ Attach` step is automated (attach_nonspell_test).
    EXPECT_TRUE(rules::checkAbilityLink(rules::ScriptAbility::parse("DB$ Attach | ValidTgts$ Creature")).isEmpty());
    // Moving an Aura and untargeted shapes stay manual.
    EXPECT_FALSE(rules::checkAbilityLink(rules::ScriptAbility::parse("AB$ Attach | Cost$ 2 | ValidTgts$ Creature | Move$ True"))
                     .isEmpty());
    // ATTACH-SELF: a Self host whose object is also Self (absent here) would attach the permanent to itself; naming
    // another card as the object still attaches it to the source.
    EXPECT_FALSE(rules::checkAbilityLink(rules::ScriptAbility::parse("AB$ Attach | Cost$ 2 | Defined$ Self")).isEmpty());
    EXPECT_TRUE(rules::checkAbilityLink(rules::ScriptAbility::parse(
                                            "AB$ Attach | Cost$ 2 | Defined$ Self | Object$ Valid Creature.YouCtrl"))
                    .isEmpty());
}

TEST_F(EquipEffectTest, EquipAttachesAndUndoDetaches)
{
    startGame();
    Server_Card *blade = put(players[0], "Test Blade", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(blade, nullptr);
    ASSERT_NE(bear, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(activate(players[0], blade, 0, ges), Response::RespOk);
    Server_Card *token = stackTop(players[0]);
    ASSERT_NE(token, nullptr);
    EXPECT_TRUE(token->isOfferedAbility());
    EXPECT_EQ(token->getOfferedAbility(), 0);
    // Nothing moves until the token resolves.
    EXPECT_EQ(blade->getParentCard(), nullptr);

    ASSERT_EQ(arrow(players[0], token, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], token), Response::RespOk);
    EXPECT_EQ(blade->getParentCard(), bear);
    EXPECT_TRUE(bear->getAttachedCards().contains(blade));
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCard(blade->getId()), blade);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(blade->getParentCard(), nullptr);
    EXPECT_TRUE(bear->getAttachedCards().isEmpty());
}

TEST_F(EquipEffectTest, ReEquippingMovesItAndUndoReturnsIt)
{
    startGame();
    Server_Card *blade = put(players[0], "Test Blade", ZoneNames::TABLE);
    Server_Card *first = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *second = put(players[0], "Test Bear", ZoneNames::TABLE);
    for (Server_Card *host : {first, second}) {
        GameEventStorage ges;
        ASSERT_EQ(activate(players[0], blade, 0, ges), Response::RespOk);
        Server_Card *token = stackTop(players[0]);
        ASSERT_EQ(arrow(players[0], token, host), Response::RespOk);
        ASSERT_EQ(resolve(players[0], token), Response::RespOk);
        EXPECT_EQ(blade->getParentCard(), host);
    }
    EXPECT_TRUE(first->getAttachedCards().isEmpty());
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(blade->getParentCard(), first);
}

TEST_F(EquipEffectTest, ASpellsCostAndStaticsDoNotBlockTheAttach)
{
    // The Blade's static is not one the server runs; the attach still is.
    startGame();
    Server_Card *blade = put(players[0], "Test Blade", ZoneNames::TABLE);
    GameEventStorage ges;
    EXPECT_EQ(activate(players[0], blade, 0, ges), Response::RespOk);
    EXPECT_NE(stackTop(players[0]), nullptr);
}

TEST_F(EquipEffectTest, TheTargetMustBeLegal)
{
    startGame();
    Server_Card *banner = put(players[0], "Test Banner", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE); // not Legendary
    GameEventStorage ges;
    ASSERT_EQ(activate(players[0], banner, 0, ges), Response::RespOk);
    Server_Card *token = stackTop(players[0]);
    ASSERT_EQ(arrow(players[0], token, bear), Response::RespOk);
    EXPECT_NE(resolve(players[0], token), Response::RespOk);
    EXPECT_EQ(banner->getParentCard(), nullptr);
    EXPECT_NE(zone(players[0], ZoneNames::STACK)->getCard(token->getId()), nullptr);
}

TEST_F(EquipEffectTest, ONaginataCantEquipACreatureWithPowerUnderThreeButEquipsHillGiantAndUndoes)
{
    // CANTATTACH: `ValidCard$ Card.Self | Target$ Creature.powerLT3` is checked when the Equip resolves.
    startGame();
    Server_Card *naginata = put(players[0], "Test Equipment Alpha", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *giant = put(players[0], "Test Creature Charlie", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(activate(players[0], naginata, 0, ges), Response::RespOk);
    Server_Card *token = stackTop(players[0]);
    ASSERT_EQ(arrow(players[0], token, bear), Response::RespOk);
    EXPECT_NE(resolve(players[0], token), Response::RespOk); // a 2/2: refused, nothing moves
    EXPECT_EQ(naginata->getParentCard(), nullptr);
    EXPECT_NE(zone(players[0], ZoneNames::STACK)->getCard(token->getId()), nullptr);

    GameEventStorage again;
    ASSERT_EQ(activate(players[0], naginata, 0, again), Response::RespOk);
    token = stackTop(players[0]);
    ASSERT_EQ(arrow(players[0], token, giant), Response::RespOk);
    ASSERT_EQ(resolve(players[0], token), Response::RespOk); // a 3/3: the static doesn't apply
    EXPECT_EQ(naginata->getParentCard(), giant);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(naginata->getParentCard(), nullptr);
    EXPECT_TRUE(giant->getAttachedCards().isEmpty());
}

TEST_F(EquipEffectTest, GoblinBrawlerCantBeEquipped)
{
    // CANTATTACH: `ValidCard$ Card.Equipment | Target$ Card.Self` on the host refuses any Equipment.
    startGame();
    Server_Card *blade = put(players[0], "Test Blade", ZoneNames::TABLE);
    Server_Card *brawler = put(players[0], "Test Creature Bravo", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(activate(players[0], blade, 0, ges), Response::RespOk);
    Server_Card *token = stackTop(players[0]);
    ASSERT_EQ(arrow(players[0], token, brawler), Response::RespOk);
    EXPECT_NE(resolve(players[0], token), Response::RespOk);
    EXPECT_EQ(blade->getParentCard(), nullptr);
    EXPECT_TRUE(brawler->getAttachedCards().isEmpty());
}

TEST_F(EquipEffectTest, AnOpponentsCreatureIsNotYours)
{
    startGame();
    Server_Card *blade = put(players[0], "Test Blade", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(activate(players[0], blade, 0, ges), Response::RespOk);
    Server_Card *token = stackTop(players[0]);
    ASSERT_EQ(arrow(players[0], token, theirs), Response::RespOk);
    EXPECT_NE(resolve(players[0], token), Response::RespOk);
    EXPECT_EQ(blade->getParentCard(), nullptr);
}

TEST_F(EquipEffectTest, TheEquipmentComesOffWhenTheCreatureLeaves)
{
    startGame();
    Server_Card *blade = put(players[0], "Test Blade", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(activate(players[0], blade, 0, ges), Response::RespOk);
    Server_Card *token = stackTop(players[0]);
    ASSERT_EQ(arrow(players[0], token, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], token), Response::RespOk);
    ASSERT_EQ(blade->getParentCard(), bear);

    CardToMove move;
    move.set_card_id(bear->getId());
    GameEventStorage ges2;
    ASSERT_EQ(players[0]->moveCard(ges2, zone(players[0], ZoneNames::TABLE), {&move}, zone(players[0], ZoneNames::GRAVE),
                                   0, 0),
              Response::RespOk);
    EXPECT_EQ(blade->getParentCard(), nullptr);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCard(blade->getId()), blade);
    // The attach can no longer be undone: the host is gone.
    EXPECT_EQ(undoResolve(players[0]), Response::RespContextError);
}

TEST_F(EquipEffectTest, SorcerySpeedIsAdvisoryNeverABlock)
{
    startGame(); // the game starts in the untap phase, not a main phase
    Server_Card *blade = put(players[0], "Test Blade", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(activate(players[0], blade, 0, ges), Response::RespOk);
    const QStringList off = activationReasons(ges);
    ASSERT_EQ(off.size(), 1);
    EXPECT_TRUE(off.first().contains(QStringLiteral("sorcery speed")));

    // In the controller's main phase with nothing else on the stack there is nothing to say.
    game->setActivePlayer(players[0]->getPlayerId());
    game->setActivePhase(3);
    GameEventStorage clean;
    Server_Card *second = put(players[0], "Test Banner", ZoneNames::TABLE);
    // The first token is still on the stack, so the advisory fires again; clear it by moving it away.
    Server_Card *pending = stackTop(players[0]);
    CardToMove move;
    move.set_card_id(pending->getId());
    GameEventStorage away;
    ASSERT_EQ(players[0]->moveCard(away, zone(players[0], ZoneNames::STACK), {&move}, zone(players[0], ZoneNames::GRAVE),
                                   0, 0),
              Response::RespOk);
    ASSERT_EQ(activate(players[0], second, 0, clean), Response::RespOk);
    EXPECT_TRUE(activationReasons(clean).first().isEmpty());
}

TEST_F(EquipEffectTest, AnAbilityLineAndAnEquipKeywordAreBothActivatable)
{
    startGame();
    Server_Card *locket = put(players[0], "Test Locket", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    for (int index : {0, 1}) {
        GameEventStorage ges;
        ASSERT_EQ(activate(players[0], locket, index, ges), Response::RespOk) << index;
        Server_Card *token = stackTop(players[0]);
        EXPECT_EQ(token->getOfferedAbility(), index);
        ASSERT_EQ(arrow(players[0], token, bear), Response::RespOk);
        ASSERT_EQ(resolve(players[0], token), Response::RespOk);
        EXPECT_EQ(locket->getParentCard(), bear);
        ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
        EXPECT_EQ(locket->getParentCard(), nullptr);
    }
}

TEST_F(EquipEffectTest, AnEquipThatCannotBeParsedStaysManual)
{
    startGame();
    Server_Card *blade = put(players[0], "Test Pricey Blade", ZoneNames::TABLE);
    GameEventStorage ges;
    EXPECT_EQ(activate(players[0], blade, 0, ges), Response::RespFunctionNotAllowed);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 0);
    EXPECT_EQ(activate(players[0], blade, 1, ges), Response::RespContextError);
}

} // namespace
