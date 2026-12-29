/** @file valid_targets_meta_test.cpp
 *  @brief TARGET-META: prompt_text (explicit TgtPrompt$ and synthesized fallback), opponent Ward costs
 *         (mana, PayLife, multiple, granted, face-down Disguise without name leak), target_zones,
 *         allow_duplicate_targets, and eval-cache parity on Response_ValidTargets.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_eval_cache.h"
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
#include <libcockatrice/protocol/pb/command_query_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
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

const char *kPromptSpell = "Name:Prompt Exile\nManaCost:W\nTypes:Instant\n"
                           "A:SP$ ChangeZone | ValidTgts$ Creature | TgtPrompt$ Select target creature to exile | "
                           "Origin$ Battlefield | Destination$ Exile\n";
const char *kSingleCreatureSpell = "Name:Single Creature Removal\nManaCost:B\nTypes:Instant\n"
                                   "A:SP$ Destroy | ValidTgts$ Creature\n";
const char *kUpToTwoSpell = "Name:Up To Two Zap\nManaCost:1 R\nTypes:Instant\n"
                            "A:SP$ DealDamage | ValidTgts$ Any | TargetMin$ 0 | TargetMax$ 2 | NumDmg$ 1\n";
const char *kCounterSpell = "Name:Test Counter\nManaCost:U U\nTypes:Instant\n"
                            "A:SP$ Counter | TargetType$ Spell | ValidTgts$ Card\n";
const char *kGraveyardSpell = "Name:Test Reanimate\nManaCost:B\nTypes:Sorcery\n"
                              "A:SP$ ChangeZone | ValidTgts$ Creature | Origin$ Graveyard | Destination$ Battlefield\n";
const char *kPlayerOnlySpell = "Name:Test Player Drain\nManaCost:B\nTypes:Sorcery\n"
                               "A:SP$ LoseLife | ValidTgts$ Player | LifeAmount$ 2\n";
const char *kAfterStackSpell = "Name:Test After Stack\nManaCost:B\nTypes:Sorcery\n"
                              "A:SP$ DealDamage | ValidTgts$ Player | "
                              "ValidAfterStack$ Ability.IsTargeting Opponent.HasCardsInHand_Card_GE0 | NumDmg$ 2\n";
const char *kAfterStackCountSpell =
    "Name:Test After Stack Count\nManaCost:B\nTypes:Sorcery\n"
    "A:SP$ DealDamage | ValidTgts$ Player | "
    "ValidAfterStack$ Ability.IsTargeting Opponent.HasCardsInGraveyard_Creature_LEY | NumDmg$ 2\n"
    "SVar:Y:Count$ValidGraveyard Creature.YouOwn\n";
const char *kWardManaBear = "Name:Ward Mana Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\nK:Ward:2\n";
const char *kWardLifeBear = "Name:Ward Life Bear\nManaCost:1 B\nTypes:Creature Bear\nPT:2/2\nK:Ward:PayLife<3>\n";
const char *kDoubleWardBear =
    "Name:Double Ward Bear\nManaCost:2 G\nTypes:Creature Bear\nPT:2/2\nK:Ward:1\nK:Ward:Discard<1/Card>\n";
const char *kPlainBear = "Name:Plain Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n";
const char *kWardGranter = "Name:Ward Granter\nManaCost:2 W\nTypes:Enchantment\n"
                           "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Ward:1 U | Description$ "
                           "Creatures you control have ward {1}{U}.\n";
const char *kDisguiseCard = "Name:Secret Disguised Name\nManaCost:3 U\nTypes:Creature Wizard\nPT:3/3\n"
                            "K:Disguise:1 U\n";

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Prompt Exile", "Single Creature Removal", "Up To Two Zap", "Test Counter",
                             "Test Reanimate", "Test Player Drain", "Test After Stack", "Test After Stack Count",
                             "Ward Mana Bear", "Ward Life Bear", "Double Ward Bear", "Plain Bear", "Plain Bear",
                             "Ward Granter", "Secret Disguised Name"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

const Response_ValidTargets::CardRef *
findCardRef(const google::protobuf::RepeatedPtrField<Response_ValidTargets::CardRef> &refs,
            const Server_Player *owner,
            const Server_Card *card)
{
    for (const auto &ref : refs) {
        if (ref.player_id() == owner->getPlayerId() && ref.card_id() == card->getId()) {
            return &ref;
        }
    }
    return nullptr;
}

class ValidTargetsMetaTest : public ::testing::Test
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
        server.library.addScript("promptexile", kPromptSpell);
        server.library.addScript("singlecreature", kSingleCreatureSpell);
        server.library.addScript("uptotwo", kUpToTwoSpell);
        server.library.addScript("counter", kCounterSpell);
        server.library.addScript("reanimate", kGraveyardSpell);
        server.library.addScript("playerdrain", kPlayerOnlySpell);
        server.library.addScript("afterstack", kAfterStackSpell);
        server.library.addScript("afterstackcount", kAfterStackCountSpell);
        server.library.addScript("wardmana", kWardManaBear);
        server.library.addScript("wardlife", kWardLifeBear);
        server.library.addScript("doubleward", kDoubleWardBear);
        server.library.addScript("plainbear", kPlainBear);
        server.library.addScript("wardgranter", kWardGranter);
        server.library.addScript("disguise", kDisguiseCard);
        server.library.addScript("forest", "Name:Forest\nTypes:Basic Land Forest\n");
        for (int i = 0; i < 3; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
    }

    void TearDown() override
    {
        serverrules::setEvalCacheEnabledForTest(true);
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

    static Server_Card *put(Server_Player *player, const QString &name, const char *to, bool faceDown = false)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *dest = player->getZones().value(to);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                const QList<Server_Card *> before = dest->getCards();
                CardToMove move;
                move.set_card_id(i);
                move.set_face_down(faceDown);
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

    static Response_ValidTargets query(Server_Player *caster, const Server_Card *spell)
    {
        Command_QueryValidTargets cmd;
        cmd.set_card_id(spell->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(caster->cmdQueryValidTargets(cmd, rc, ges), Response::RespOk);
        const auto *re = dynamic_cast<const Response_ValidTargets *>(rc.getResponseExtension());
        EXPECT_NE(re, nullptr);
        return re ? *re : Response_ValidTargets{};
    }
};

TEST_F(ValidTargetsMetaTest, ExplicitTgtPromptPassedThrough)
{
    startGame();
    put(players[1], "Plain Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Prompt Exile", ZoneNames::STACK);

    const Response_ValidTargets res = query(players[0], spell);
    ASSERT_EQ(res.status(), Response_ValidTargets::OK) << res.reason();
    EXPECT_EQ(res.prompt_text(), "Select target creature to exile");
    EXPECT_FALSE(res.allow_duplicate_targets());
}

TEST_F(ValidTargetsMetaTest, SynthesizedFallbackPrompts)
{
    startGame();
    put(players[1], "Plain Bear", ZoneNames::TABLE);
    put(players[1], "Plain Bear", ZoneNames::GRAVE);
    put(players[1], "Single Creature Removal", ZoneNames::STACK);

    const Response_ValidTargets creatureRes =
        query(players[0], put(players[0], "Single Creature Removal", ZoneNames::STACK));
    ASSERT_EQ(creatureRes.status(), Response_ValidTargets::OK) << creatureRes.reason();
    EXPECT_FALSE(creatureRes.prompt_text().empty());
    EXPECT_NE(creatureRes.prompt_text().find("creature"), std::string::npos) << creatureRes.prompt_text();

    const Response_ValidTargets multiRes = query(players[0], put(players[0], "Up To Two Zap", ZoneNames::STACK));
    ASSERT_EQ(multiRes.status(), Response_ValidTargets::OK) << multiRes.reason();
    EXPECT_NE(multiRes.prompt_text().find("up to 2"), std::string::npos) << multiRes.prompt_text();

    const Response_ValidTargets counterRes = query(players[0], put(players[0], "Test Counter", ZoneNames::STACK));
    ASSERT_EQ(counterRes.status(), Response_ValidTargets::OK) << counterRes.reason();
    EXPECT_NE(counterRes.prompt_text().find("spell"), std::string::npos) << counterRes.prompt_text();

    const Response_ValidTargets graveRes = query(players[0], put(players[0], "Test Reanimate", ZoneNames::STACK));
    ASSERT_EQ(graveRes.status(), Response_ValidTargets::OK) << graveRes.reason();
    EXPECT_NE(graveRes.prompt_text().find("graveyard"), std::string::npos) << graveRes.prompt_text();
}

TEST_F(ValidTargetsMetaTest, OpponentWardCostsPopulatedAndSelfWardOmitted)
{
    startGame();
    Server_Card *oppManaWard = put(players[1], "Ward Mana Bear", ZoneNames::TABLE);
    Server_Card *oppLifeWard = put(players[1], "Ward Life Bear", ZoneNames::TABLE);
    Server_Card *oppDoubleWard = put(players[1], "Double Ward Bear", ZoneNames::TABLE);
    Server_Card *ownManaWard = put(players[0], "Ward Mana Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Single Creature Removal", ZoneNames::STACK);

    const Response_ValidTargets res = query(players[0], spell);
    ASSERT_EQ(res.status(), Response_ValidTargets::OK) << res.reason();

    const auto *manaRef = findCardRef(res.legal_cards(), players[1], oppManaWard);
    ASSERT_NE(manaRef, nullptr);
    ASSERT_EQ(manaRef->ward_costs_size(), 1);
    EXPECT_EQ(manaRef->ward_costs(0), "{2}");

    const auto *lifeRef = findCardRef(res.legal_cards(), players[1], oppLifeWard);
    ASSERT_NE(lifeRef, nullptr);
    ASSERT_EQ(lifeRef->ward_costs_size(), 1);
    EXPECT_EQ(lifeRef->ward_costs(0), "Pay 3 life");

    const auto *doubleRef = findCardRef(res.legal_cards(), players[1], oppDoubleWard);
    ASSERT_NE(doubleRef, nullptr);
    ASSERT_EQ(doubleRef->ward_costs_size(), 2);
    EXPECT_EQ(doubleRef->ward_costs(0), "{1}");
    EXPECT_EQ(doubleRef->ward_costs(1), "Discard 1 Card");

    const auto *ownRef = findCardRef(res.legal_cards(), players[0], ownManaWard);
    ASSERT_NE(ownRef, nullptr);
    EXPECT_EQ(ownRef->ward_costs_size(), 0);
}

TEST_F(ValidTargetsMetaTest, GrantedWardAndFaceDownDisguiseWard)
{
    startGame();
    put(players[1], "Ward Granter", ZoneNames::TABLE);
    Server_Card *grantedBear = put(players[1], "Plain Bear", ZoneNames::TABLE);
    Server_Card *disguised = put(players[1], "Secret Disguised Name", ZoneNames::TABLE, true);
    Server_Card *spell = put(players[0], "Single Creature Removal", ZoneNames::STACK);

    const Response_ValidTargets res = query(players[0], spell);
    ASSERT_EQ(res.status(), Response_ValidTargets::OK) << res.reason();

    const auto *grantedRef = findCardRef(res.legal_cards(), players[1], grantedBear);
    ASSERT_NE(grantedRef, nullptr);
    ASSERT_EQ(grantedRef->ward_costs_size(), 1);
    EXPECT_EQ(grantedRef->ward_costs(0), "{1}{U}");

    const auto *disguisedRef = findCardRef(res.legal_cards(), players[1], disguised);
    ASSERT_NE(disguisedRef, nullptr);
    ASSERT_GE(disguisedRef->ward_costs_size(), 1);
    EXPECT_EQ(disguisedRef->ward_costs(0), "{2}");

    EXPECT_EQ(res.prompt_text().find("Secret Disguised Name"), std::string::npos);
    EXPECT_EQ(res.reason().find("Secret Disguised Name"), std::string::npos);
    for (const auto &cost : disguisedRef->ward_costs()) {
        EXPECT_EQ(cost.find("Secret Disguised Name"), std::string::npos);
    }
}

TEST_F(ValidTargetsMetaTest, TargetZonesAndAllowDuplicateTargets)
{
    startGame();
    put(players[1], "Plain Bear", ZoneNames::TABLE);
    put(players[1], "Plain Bear", ZoneNames::GRAVE);
    put(players[1], "Single Creature Removal", ZoneNames::STACK);

    const Response_ValidTargets tableRes =
        query(players[0], put(players[0], "Single Creature Removal", ZoneNames::STACK));
    ASSERT_EQ(tableRes.status(), Response_ValidTargets::OK) << tableRes.reason();
    ASSERT_EQ(tableRes.target_zones_size(), 1);
    EXPECT_EQ(tableRes.target_zones(0), "table");
    EXPECT_FALSE(tableRes.allow_duplicate_targets());

    const Response_ValidTargets graveRes = query(players[0], put(players[0], "Test Reanimate", ZoneNames::STACK));
    ASSERT_EQ(graveRes.status(), Response_ValidTargets::OK) << graveRes.reason();
    ASSERT_EQ(graveRes.target_zones_size(), 1);
    EXPECT_EQ(graveRes.target_zones(0), "grave");
    EXPECT_FALSE(graveRes.allow_duplicate_targets());

    const Response_ValidTargets stackRes = query(players[0], put(players[0], "Test Counter", ZoneNames::STACK));
    ASSERT_EQ(stackRes.status(), Response_ValidTargets::OK) << stackRes.reason();
    ASSERT_EQ(stackRes.target_zones_size(), 1);
    EXPECT_EQ(stackRes.target_zones(0), "stack");
    EXPECT_FALSE(stackRes.allow_duplicate_targets());

    const Response_ValidTargets playerRes = query(players[0], put(players[0], "Test Player Drain", ZoneNames::STACK));
    ASSERT_EQ(playerRes.status(), Response_ValidTargets::OK) << playerRes.reason();
    EXPECT_EQ(playerRes.target_zones_size(), 0);
    EXPECT_FALSE(playerRes.allow_duplicate_targets());
}

TEST_F(ValidTargetsMetaTest, BattlefieldOriginChangeZoneTargetsOnlyTheBattlefield)
{
    startGame();
    Server_Card *tableBear = put(players[1], "Plain Bear", ZoneNames::TABLE);
    Server_Card *graveBear = put(players[1], "Plain Bear", ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Prompt Exile", ZoneNames::STACK);
    ASSERT_NE(tableBear, nullptr);
    ASSERT_NE(graveBear, nullptr);

    const Response_ValidTargets res = query(players[0], spell);
    ASSERT_EQ(res.status(), Response_ValidTargets::OK) << res.reason();
    ASSERT_EQ(res.target_zones_size(), 1);
    EXPECT_EQ(res.target_zones(0), "table");
    EXPECT_NE(findCardRef(res.legal_cards(), players[1], tableBear), nullptr);
    EXPECT_EQ(findCardRef(res.legal_cards(), players[1], graveBear), nullptr);
    EXPECT_EQ(findCardRef(res.unknown_cards(), players[1], graveBear), nullptr);
}

TEST_F(ValidTargetsMetaTest, AfterStackSelectorBaseRestrictsPlayerTargets)
{
    startGame();
    const Response_ValidTargets res = query(players[0], put(players[0], "Test After Stack", ZoneNames::STACK));
    ASSERT_EQ(res.status(), Response_ValidTargets::OK) << res.reason();
    // `Ability.IsTargeting Opponent.HasCardsInHand_...`: the counted form's base is part of the selector, so the
    // caster is never offered even though it holds enough cards.
    QList<int> legal;
    for (int id : res.legal_player_ids()) {
        legal.append(id);
    }
    EXPECT_FALSE(legal.contains(players[0]->getPlayerId()));
    EXPECT_TRUE(legal.contains(players[1]->getPlayerId()));
    EXPECT_TRUE(legal.contains(players[2]->getPlayerId()));
}

TEST_F(ValidTargetsMetaTest, AfterStackCountedFormWorksOutItsSVarAmount)
{
    startGame();
    // Y counts your creature cards in the graveyard (2). The opponent's one creature card passes `LEY` only when
    // that count sees the board: with no players behind it Y would read 0 and the opponent would not be offered.
    put(players[0], "Plain Bear", ZoneNames::GRAVE);
    put(players[0], "Plain Bear", ZoneNames::GRAVE);
    put(players[1], "Plain Bear", ZoneNames::GRAVE);
    const Response_ValidTargets res = query(players[0], put(players[0], "Test After Stack Count", ZoneNames::STACK));
    ASSERT_EQ(res.status(), Response_ValidTargets::OK) << res.reason();
    QList<int> legal;
    for (int id : res.legal_player_ids()) {
        legal.append(id);
    }
    EXPECT_TRUE(legal.contains(players[1]->getPlayerId()));
}

TEST_F(ValidTargetsMetaTest, EvalCacheParity)
{
    startGame();
    put(players[1], "Ward Granter", ZoneNames::TABLE);
    put(players[1], "Ward Mana Bear", ZoneNames::TABLE);
    put(players[1], "Plain Bear", ZoneNames::TABLE);
    put(players[1], "Secret Disguised Name", ZoneNames::TABLE, true);
    Server_Card *spell = put(players[0], "Single Creature Removal", ZoneNames::STACK);

    serverrules::setEvalCacheEnabledForTest(true);
    const Response_ValidTargets cached = query(players[0], spell);

    serverrules::setEvalCacheEnabledForTest(false);
    const Response_ValidTargets uncached = query(players[0], spell);

    ASSERT_EQ(cached.status(), Response_ValidTargets::OK);
    ASSERT_EQ(uncached.status(), Response_ValidTargets::OK);
    EXPECT_EQ(cached.prompt_text(), uncached.prompt_text());
    EXPECT_EQ(cached.allow_duplicate_targets(), uncached.allow_duplicate_targets());
    ASSERT_EQ(cached.target_zones_size(), uncached.target_zones_size());
    for (int i = 0; i < cached.target_zones_size(); ++i) {
        EXPECT_EQ(cached.target_zones(i), uncached.target_zones(i));
    }
    ASSERT_EQ(cached.legal_cards_size(), uncached.legal_cards_size());
    for (int i = 0; i < cached.legal_cards_size(); ++i) {
        EXPECT_EQ(cached.legal_cards(i).card_id(), uncached.legal_cards(i).card_id());
        EXPECT_EQ(cached.legal_cards(i).ward_costs_size(), uncached.legal_cards(i).ward_costs_size());
        for (int j = 0; j < cached.legal_cards(i).ward_costs_size(); ++j) {
            EXPECT_EQ(cached.legal_cards(i).ward_costs(j), uncached.legal_cards(i).ward_costs(j));
        }
    }
}

} // namespace
