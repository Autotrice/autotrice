/** @file aura_enchant_only_test.cpp
 *  @brief W10-AURA-ATTACH: an Aura whose script has only `K:Enchant:` (no `SP$ Attach`, as in nearly every Forge Aura)
 *         attaches to its target on Resolve; a target that left or can't be enchanted (CantAttach) fizzles it to the
 *         graveyard; undo, reconnect and automation off. Scripts are made-up cards.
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
#include "game/server_sba.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_query_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_state_changed.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/server_message.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// `RNG_Abstract *rng` is defined by the linked server library; tests only assign it.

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
const char *kOppAura = "Name:Test Opp Aura\nManaCost:1 W\nTypes:Enchantment Aura\nK:Enchant:Creature.OppCtrl\n";
const char *kPlayerAura = "Name:Test Player Aura\nManaCost:1 B\nTypes:Enchantment Aura Curse\nK:Enchant:Player\n";
const char *kGraveAura =
    "Name:Test Grave Aura\nManaCost:1 B\nTypes:Enchantment Aura\nK:Enchant:Creature.inZoneGraveyard:creature card in a "
    "graveyard\n";
const char *kRock = "Name:Test Rock\nManaCost:1\nTypes:Artifact\n";
const char *kBear = "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n";
const char *kWardedBear =
    "Name:Test Warded Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"
    "S:Mode$ CantAttach | ValidCard$ Aura | Target$ Card.Self | Description$ Can't be enchanted.\n";
const char *kProWhiteBear =
    "Name:Test Pro White Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\nK:Protection from white\n";

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Aura", "Test Opp Aura", "Test Player Aura", "Test Bear", "Test Warded Bear",
                             "Test Bear", "Test Pro White Bear", "Test Grave Aura", "Test Grave Aura", "Test Rock"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class AuraEnchantOnlyTest : public ::testing::Test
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
        server.library.addScript("aura", kAura);
        server.library.addScript("oppaura", kOppAura);
        server.library.addScript("playeraura", kPlayerAura);
        server.library.addScript("warded", kWardedBear);
        server.library.addScript("prowhite", kProWhiteBear);
        server.library.addScript("graveaura", kGraveAura);
        server.library.addScript("rock", kRock);
        server.library.addScript("bear", kBear);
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

    void startGame(bool automate = true)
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

    static Response::ResponseCode attachCard(Server_Player *player, Server_Card *card, Server_Card *host)
    {
        Command_AttachCard cmd;
        cmd.set_start_zone(ZoneNames::TABLE);
        cmd.set_card_id(card->getId());
        cmd.set_target_player_id(host->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(ZoneNames::TABLE);
        cmd.set_target_card_id(host->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdAttachCard(cmd, rc, ges);
    }

    QList<SbaFinding> sbasOfKind(SbaFinding::Kind kind)
    {
        QList<SbaFinding> out;
        for (const SbaFinding &finding : computeAdvisorySbas(game, server.library)) {
            if (finding.kind == kind) {
                out.append(finding);
            }
        }
        return out;
    }

    const rules::CardFace &face(const QString &name) const
    {
        const auto lookup = server.library.find(name);
        EXPECT_TRUE(lookup);
        return lookup.script->faces[lookup.face];
    }
};

TEST_F(AuraEnchantOnlyTest, ResolvingAttachesToTheTargetAndUndoPutsItBack)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *aura = put(players[0], "Test Aura", ZoneNames::STACK);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(aura, nullptr);
    const int auraId = aura->getId();
    ASSERT_EQ(arrow(players[0], aura, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], aura), Response::RespOk);

    Server_Card *onTable = zone(players[0], ZoneNames::TABLE)->getCard(auraId);
    ASSERT_NE(onTable, nullptr);
    EXPECT_EQ(onTable->getParentCard(), bear);
    EXPECT_TRUE(bear->getAttachedCards().contains(onTable));
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 0);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCard(auraId), nullptr);
    ASSERT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1);
    EXPECT_TRUE(bear->getAttachedCards().isEmpty());
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 0);
}

TEST_F(AuraEnchantOnlyTest, ATargetThatLeftBeforeResolveFizzlesTheAuraToTheGraveyard)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *aura = put(players[0], "Test Aura", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], aura, bear), Response::RespOk);
    CardToMove move;
    move.set_card_id(bear->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[1]->moveCard(ges, zone(players[1], ZoneNames::TABLE), {&move}, zone(players[1], ZoneNames::GRAVE),
                                   0, 0),
              Response::RespOk);
    const int auraId = aura->getId();
    ASSERT_EQ(resolve(players[0], aura), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCard(auraId), nullptr);
    ASSERT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().first()->getName(), QStringLiteral("Test Aura"));

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1);
}

TEST_F(AuraEnchantOnlyTest, ACantAttachStaticFizzlesTheAuraAndUndoBringsItBack)
{
    startGame();
    Server_Card *warded = put(players[1], "Test Warded Bear", ZoneNames::TABLE);
    Server_Card *aura = put(players[0], "Test Aura", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], aura, warded), Response::RespOk);
    const int auraId = aura->getId();
    ASSERT_EQ(resolve(players[0], aura), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCard(auraId), nullptr);
    EXPECT_TRUE(warded->getAttachedCards().isEmpty());
    ASSERT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 0);
    ASSERT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1);
}

TEST_F(AuraEnchantOnlyTest, AnArrowAtACreatureWithProtectionFromTheAuraIsRefusedAndNothingAttaches)
{
    // 702.16b: a white Aura can't target a creature with protection from white, so the arrow was never a legal
    // target; Resolve is the usual refusal (as for any drawn-illegal arrow) and the Aura stays on the stack.
    startGame();
    Server_Card *pro = put(players[1], "Test Pro White Bear", ZoneNames::TABLE);
    Server_Card *aura = put(players[0], "Test Aura", ZoneNames::STACK);
    ASSERT_NE(pro, nullptr);
    ASSERT_NE(aura, nullptr);
    ASSERT_EQ(arrow(players[0], aura, pro), Response::RespOk);
    EXPECT_NE(resolve(players[0], aura), Response::RespOk);
    EXPECT_NE(zone(players[0], ZoneNames::STACK)->getCard(aura->getId()), nullptr);
    EXPECT_TRUE(pro->getAttachedCards().isEmpty());
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 0);
}

TEST_F(AuraEnchantOnlyTest, AnIllegalDrawnTargetIsTheUsualRefusalAndTheAuraStaysOnTheStack)
{
    startGame();
    Server_Card *ownBear = put(players[0], "Test Bear", ZoneNames::TABLE); // the Aura says Creature.OppCtrl
    Server_Card *aura = put(players[0], "Test Opp Aura", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], aura, ownBear), Response::RespOk);
    EXPECT_EQ(resolve(players[0], aura), Response::RespContextError);
    EXPECT_NE(zone(players[0], ZoneNames::STACK)->getCard(aura->getId()), nullptr);
    EXPECT_TRUE(ownBear->getAttachedCards().isEmpty());
}

TEST_F(AuraEnchantOnlyTest, NoArrowAsksForTheTargetThenAttachesAndUndoPutsItBack)
{
    // 303.4a: an Aura spell has a target; with none drawn, resolving asks for it (#637).
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *aura = put(players[0], "Test Aura", ZoneNames::STACK);
    const int auraId = aura->getId();
    ASSERT_EQ(resolve(players[0], aura), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCard(auraId), nullptr);

    Command_PromptResponse cmd;
    cmd.set_prompt_id(game->getPendingResolve()->promptId);
    cmd.add_option(0);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdPromptResponse(cmd, rc, ges), Response::RespOk);
    Server_Card *onTable = zone(players[0], ZoneNames::TABLE)->getCard(auraId);
    ASSERT_NE(onTable, nullptr);
    EXPECT_EQ(onTable->getParentCard(), bear);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCard(auraId), nullptr);
    EXPECT_TRUE(bear->getAttachedCards().isEmpty());
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1);
}

TEST_F(AuraEnchantOnlyTest, NoArrowAndNothingToEnchantIsRefusedAndTheAuraStaysOnTheStack)
{
    startGame();
    Server_Card *aura = put(players[0], "Test Aura", ZoneNames::STACK);
    const int auraId = aura->getId();
    EXPECT_EQ(resolve(players[0], aura), Response::RespContextError);
    EXPECT_NE(zone(players[0], ZoneNames::STACK)->getCard(auraId), nullptr);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 0);
}

TEST_F(AuraEnchantOnlyTest, TheValidTargetQueryListsWhatTheAuraCanEnchant)
{
    // The client asks this at cast to prompt for the target.
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *aura = put(players[0], "Test Aura", ZoneNames::STACK);
    Command_QueryValidTargets cmd;
    cmd.set_card_id(aura->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdQueryValidTargets(cmd, rc, ges), Response::RespOk);
    const auto *re = dynamic_cast<const Response_ValidTargets *>(rc.getResponseExtension());
    ASSERT_NE(re, nullptr);
    EXPECT_EQ(re->status(), Response_ValidTargets::OK) << re->reason();
    ASSERT_EQ(re->legal_cards_size(), 1);
    EXPECT_EQ(re->legal_cards(0).card_id(), bear->getId());
}

TEST_F(AuraEnchantOnlyTest, AGraveyardEnchantAuraListsCreatureCardsInGraveyardsOnly)
{
    startGame();
    Server_Card *live = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *dead = put(players[2], "Test Bear", ZoneNames::GRAVE);
    Server_Card *rock = put(players[1], "Test Rock", ZoneNames::GRAVE);
    Server_Card *aura = put(players[0], "Test Grave Aura", ZoneNames::STACK);
    ASSERT_NE(dead, nullptr);
    Command_QueryValidTargets cmd;
    cmd.set_card_id(aura->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdQueryValidTargets(cmd, rc, ges), Response::RespOk);
    const auto *re = dynamic_cast<const Response_ValidTargets *>(rc.getResponseExtension());
    ASSERT_NE(re, nullptr);
    EXPECT_EQ(re->status(), Response_ValidTargets::OK) << re->reason();
    ASSERT_EQ(re->legal_cards_size(), 1);
    EXPECT_EQ(re->legal_cards(0).card_id(), dead->getId());
    EXPECT_EQ(re->legal_cards(0).zone(), std::string(ZoneNames::GRAVE));
    EXPECT_EQ(re->legal_cards(0).player_id(), players[2]->getPlayerId());
    Q_UNUSED(live);
    Q_UNUSED(rock);
}

TEST_F(AuraEnchantOnlyTest, AnArrowAtACreatureCardInAGraveyardIsAcceptedOnCast)
{
    startGame();
    Server_Card *dead = put(players[1], "Test Bear", ZoneNames::GRAVE);
    Server_Card *rock = put(players[1], "Test Rock", ZoneNames::GRAVE);
    Server_Card *aura = put(players[0], "Test Grave Aura", ZoneNames::STACK);
    EXPECT_EQ(arrow(players[0], aura, dead), Response::RespOk);
    // A drawn arrow is judged at resolve: the non-creature graveyard card is no legal target.
    Server_Card *aura2 = put(players[0], "Test Grave Aura", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], aura2, rock), Response::RespOk);
    EXPECT_EQ(resolve(players[0], aura2), Response::RespContextError);
}

TEST_F(AuraEnchantOnlyTest, AnAuraResolvesOntoTheBattlefieldAttachedToAGraveyardCard)
{
    // GRAVE-HOST: Animate Dead / Dance of the Dead enter attached to a card in a graveyard.
    startGame();
    Server_Card *dead = put(players[1], "Test Bear", ZoneNames::GRAVE);
    Server_Card *aura = put(players[0], "Test Grave Aura", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], aura, dead), Response::RespOk);
    const int auraId = aura->getId();
    ASSERT_EQ(resolve(players[0], aura), Response::RespOk);

    Server_Card *onTable = zone(players[0], ZoneNames::TABLE)->getCard(auraId);
    ASSERT_NE(onTable, nullptr);
    EXPECT_EQ(onTable->getEnchantedGraveCardId(), dead->getId());
    EXPECT_EQ(onTable->getEnchantedGraveOwnerId(), players[1]->getPlayerId());
    EXPECT_TRUE(sbasOfKind(SbaFinding::UnattachedAura).isEmpty());

    // undo puts the Aura back on the stack with no host
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCard(auraId), nullptr);
    ASSERT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().first()->getEnchantedGraveCardId(), -1);
}

TEST_F(AuraEnchantOnlyTest, TheStateBasedActionBinsAGraveyardHostedAuraWhenItsCardLeavesTheGraveyard)
{
    startGame();
    Server_Card *dead = put(players[1], "Test Bear", ZoneNames::GRAVE);
    Server_Card *aura = put(players[0], "Test Grave Aura", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], aura, dead), Response::RespOk);
    const int auraId = aura->getId();
    ASSERT_EQ(resolve(players[0], aura), Response::RespOk);
    ASSERT_TRUE(sbasOfKind(SbaFinding::UnattachedAura).isEmpty());

    Server_CardZone *grave = zone(players[1], ZoneNames::GRAVE);
    CardToMove move;
    move.set_card_id(dead->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[1]->moveCard(ges, grave, {&move}, zone(players[1], ZoneNames::EXILE), 0, 0), Response::RespOk);

    const QList<SbaFinding> found = sbasOfKind(SbaFinding::UnattachedAura);
    ASSERT_EQ(found.size(), 1);
    EXPECT_EQ(found.first().cardIds, QList<int>{auraId});
}

TEST_F(AuraEnchantOnlyTest, AnAuraOnAHostThatHasProtectionFromItIsBinnedByTheStateBasedAction)
{
    // CR 704.5m / 303.4d: Pacifism on a creature, then the creature gains protection from white.
    startGame();
    Server_Card *pro = put(players[1], "Test Pro White Bear", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *aura = put(players[0], "Test Aura", ZoneNames::TABLE);
    ASSERT_NE(pro, nullptr);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(aura, nullptr);
    ASSERT_EQ(attachCard(players[0], aura, bear), Response::RespOk);
    EXPECT_TRUE(sbasOfKind(SbaFinding::UnattachedAura).isEmpty());

    ASSERT_EQ(attachCard(players[0], aura, pro), Response::RespOk); // the host now has protection from white
    const QList<SbaFinding> found = sbasOfKind(SbaFinding::UnattachedAura);
    ASSERT_EQ(found.size(), 1);
    EXPECT_TRUE(found.first().reason.contains(QStringLiteral("protection")));

    GameEventStorage ges;
    runAdvisorySbas(game, server.library, ges, false);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCard(aura->getId()), nullptr);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1);
    EXPECT_TRUE(pro->getAttachedCards().isEmpty());
}

TEST_F(AuraEnchantOnlyTest, AnAuraAttachedByHandToAHostItCantEnchantStays)
{
    // #4185: the players may treat the land as a creature, so the Aura is only reported.
    startGame();
    Server_Card *forest = put(players[1], "Forest", ZoneNames::TABLE);
    Server_Card *aura = put(players[0], "Test Aura", ZoneNames::TABLE);
    ASSERT_EQ(attachCard(players[0], aura, forest), Response::RespOk);
    GameEventStorage ges;
    runAdvisorySbas(game, server.library, ges, false);
    EXPECT_EQ(aura->getParentCard(), forest);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCard(aura->getId()), aura);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 0);
    EXPECT_EQ(sbasOfKind(SbaFinding::UnattachedAura).size(), 1);
}

TEST_F(AuraEnchantOnlyTest, ResolvingACurseAttachesToTheTargetedPlayerAndUndoPutsItBack)
{
    // W14-CURSE-ATTACH: `K:Enchant:Player`/`Enchant:Opponent` (a Curse) attaches to a player directly, not a card.
    startGame();
    Server_Card *curse = put(players[0], "Test Player Aura", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], curse, players[1]), Response::RespOk);
    const int curseId = curse->getId();
    ASSERT_EQ(resolve(players[0], curse), Response::RespOk);

    Server_Card *onTable = zone(players[0], ZoneNames::TABLE)->getCard(curseId);
    ASSERT_NE(onTable, nullptr);
    EXPECT_EQ(onTable->getParentCard(), nullptr); // attached to a player, not a card
    EXPECT_EQ(onTable->getEnchantedPlayerId(), players[1]->getPlayerId());
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 0);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCard(curseId), nullptr);
    ASSERT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().first()->getEnchantedPlayerId(), -1);
}

TEST_F(AuraEnchantOnlyTest, TheStateBasedActionReadsACurseAsAttachedToItsPlayer)
{
    // AURA-SBA: a Curse on a player is attached through enchantedPlayerId; one on nothing is not.
    startGame();
    Server_Card *curse = put(players[0], "Test Player Aura", ZoneNames::TABLE);
    ASSERT_NE(curse, nullptr);
    EXPECT_EQ(sbasOfKind(SbaFinding::UnattachedAura).size(), 1); // on nothing yet

    curse->setEnchantedPlayerId(players[1]->getPlayerId());
    EXPECT_TRUE(sbasOfKind(SbaFinding::UnattachedAura).isEmpty());
}

TEST_F(AuraEnchantOnlyTest, TheStateBasedActionJudgesTheHostAgainstTheEnchantRestriction)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *forest = put(players[1], "Forest", ZoneNames::TABLE);
    Server_Card *aura = put(players[0], "Test Aura", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    ASSERT_EQ(attachCard(players[0], aura, bear), Response::RespOk);
    EXPECT_TRUE(sbasOfKind(SbaFinding::UnattachedAura).isEmpty()); // Enchant:Creature on a creature

    ASSERT_EQ(attachCard(players[0], aura, forest), Response::RespOk); // moved by hand onto a land
    const QList<SbaFinding> found = sbasOfKind(SbaFinding::UnattachedAura);
    ASSERT_EQ(found.size(), 1);
    EXPECT_EQ(found.first().cardIds, QList<int>{aura->getId()});
    EXPECT_TRUE(found.first().reason.contains(QStringLiteral("can't enchant")));
}

TEST_F(AuraEnchantOnlyTest, WithAutomationOffACurseStaysManual)
{
    startGame(false);
    Server_Card *curse = put(players[0], "Test Player Aura", ZoneNames::STACK);
    const int curseId = curse->getId();
    ASSERT_EQ(arrow(players[0], curse, players[1]), Response::RespOk);
    resolve(players[0], curse); // whatever it answers, it must not attach on its own
    Server_CardZone *stack = zone(players[0], ZoneNames::STACK);
    if (Server_Card *stillOnStack = stack->getCard(curseId)) {
        EXPECT_EQ(stillOnStack->getEnchantedPlayerId(), -1);
    } else {
        EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCard(curseId)->getEnchantedPlayerId(), -1);
    }
}

TEST_F(AuraEnchantOnlyTest, TheAttachmentSurvivesAReconnect)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *aura = put(players[0], "Test Aura", ZoneNames::STACK);
    const int auraId = aura->getId();
    ASSERT_EQ(arrow(players[0], aura, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], aura), Response::RespOk);

    ResponseContainer rc(1);
    game->createGameJoinedEvent(players[1], rc, true);
    bool sawAttached = false;
    for (const auto &item : rc.getPostResponseQueue()) {
        if (item.first != ServerMessage::GAME_EVENT_CONTAINER) {
            continue;
        }
        const auto *gec = static_cast<const GameEventContainer *>(item.second);
        for (int i = 0; i < gec->event_list_size(); ++i) {
            if (!gec->event_list(i).HasExtension(Event_GameStateChanged::ext)) {
                continue;
            }
            const auto &state = gec->event_list(i).GetExtension(Event_GameStateChanged::ext);
            for (const auto &player : state.player_list()) {
                for (const auto &zoneInfo : player.zone_list()) {
                    for (const auto &card : zoneInfo.card_list()) {
                        if (card.id() == auraId && zoneInfo.name() == ZoneNames::TABLE) {
                            sawAttached = card.attach_card_id() == bear->getId() &&
                                          card.attach_player_id() == players[1]->getPlayerId();
                        }
                    }
                }
            }
        }
    }
    EXPECT_TRUE(sawAttached);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCard(auraId)->getParentCard(), bear);
}

TEST_F(AuraEnchantOnlyTest, ACurseAttachmentSurvivesAReconnect)
{
    startGame();
    Server_Card *curse = put(players[0], "Test Player Aura", ZoneNames::STACK);
    const int curseId = curse->getId();
    ASSERT_EQ(arrow(players[0], curse, players[1]), Response::RespOk);
    ASSERT_EQ(resolve(players[0], curse), Response::RespOk);

    ResponseContainer rc(1);
    game->createGameJoinedEvent(players[1], rc, true);
    bool sawAttached = false;
    for (const auto &item : rc.getPostResponseQueue()) {
        if (item.first != ServerMessage::GAME_EVENT_CONTAINER) {
            continue;
        }
        const auto *gec = static_cast<const GameEventContainer *>(item.second);
        for (int i = 0; i < gec->event_list_size(); ++i) {
            if (!gec->event_list(i).HasExtension(Event_GameStateChanged::ext)) {
                continue;
            }
            const auto &state = gec->event_list(i).GetExtension(Event_GameStateChanged::ext);
            for (const auto &player : state.player_list()) {
                for (const auto &zoneInfo : player.zone_list()) {
                    for (const auto &card : zoneInfo.card_list()) {
                        if (card.id() == curseId && zoneInfo.name() == ZoneNames::TABLE) {
                            // Attached to a player directly: attach_card_id stays at its -1 default.
                            sawAttached =
                                card.attach_player_id() == players[1]->getPlayerId() && card.attach_card_id() == -1;
                        }
                    }
                }
            }
        }
    }
    EXPECT_TRUE(sawAttached);
}

TEST_F(AuraEnchantOnlyTest, WithAutomationOffNothingIsAttached)
{
    startGame(false);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *aura = put(players[0], "Test Aura", ZoneNames::STACK);
    const int auraId = aura->getId();
    ASSERT_EQ(arrow(players[0], aura, bear), Response::RespOk);
    resolve(players[0], aura); // whatever it answers, it must not attach or fizzle on its own
    EXPECT_TRUE(bear->getAttachedCards().isEmpty());
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 0);
    // By hand the player can still move the Aura across.
    Server_CardZone *stack = zone(players[0], ZoneNames::STACK);
    if (stack->getCard(auraId)) {
        CardToMove move;
        move.set_card_id(auraId);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->moveCard(ges, stack, {&move}, zone(players[0], ZoneNames::TABLE), 0, 0),
                  Response::RespOk);
    }
    EXPECT_NE(zone(players[0], ZoneNames::TABLE)->getCard(auraId), nullptr);
}

} // namespace
