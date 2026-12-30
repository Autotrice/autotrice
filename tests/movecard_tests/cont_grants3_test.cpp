/** @file cont_grants3_test.cpp
 *  @brief CONT-GRANTS-3: `Continuous | AffectedDefined$ Enchanted | GainControl$ You` auras move the enchanted
 *         permanent while attached and give it back when they leave. Scripts are made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_play_permissions.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/ability_grant.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>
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
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

const char *kScripts[][2] = {
    {"aura", "Name:Test Mind Aura\nManaCost:3 U\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
             "S:Mode$ Continuous | AffectedDefined$ Enchanted | GainControl$ You | Description$ You control enchanted "
             "creature.\n"},
    {"landaura", "Name:Test Land Aura\nManaCost:3 U\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
                 "S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Land | GainControl$ You\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\n"
             "A:SP$ DealDamage | Cost$ R | ValidTgts$ Any | NumDmg$ 3 | SpellDescription$ Test Bolt deals 3 damage to "
             "any target.\n"},
    // R6a: a granted ability whose Defined$ OriginalHost names the grantor, not the receiver.
    {"relic", "Name:Test Relic\nManaCost:2\nTypes:Artifact\n"
              "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddAbility$ Mark\n"
              "SVar:Mark:AB$ PutCounter | Cost$ T | Defined$ OriginalHost | CounterType$ P1P1 | CounterNum$ 1 | "
              "SpellDescription$ Put a +1/+1 counter on ORIGINALHOST.\n"},
    // R6a: a granted ability whose cost sacrifices the grantor.
    {"sacrelic", "Name:Test Sac Relic\nManaCost:1\nTypes:Artifact\n"
                 "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddAbility$ Pay\n"
                 "SVar:Pay:AB$ Draw | Cost$ Sac<1/OriginalHost/Test Sac Relic> | NumCards$ 1 | "
                 "SpellDescription$ Sacrifice ORIGINALHOST: Draw a card.\n"},
    // R6a: a MayPlay static granted to another permanent.
    {"mentor", "Name:Test Yard Mentor\nManaCost:1 G\nTypes:Creature Human\nPT:1/1\n"
               "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddStaticAbility$ GravePermit\n"
               "SVar:GravePermit:Mode$ Continuous | Affected$ Land.YouOwn | AffectedZone$ Graveyard | MayPlay$ True | "
               "Description$ You may play lands from your graveyard.\n"},
    // R6a: a Station line whose MayPlay grant holds only at its charge threshold.
    {"station", "Name:Test Station\nManaCost:2\nTypes:Artifact\nK:Station\n"
                "S:Mode$ Continuous | AffectedDefined$ Self | Station$ 1 | AddStaticAbility$ StationPermit\n"
                "SVar:StationPermit:Mode$ Continuous | Affected$ Land.YouOwn | AffectedZone$ Graveyard | MayPlay$ "
                "True | Description$ You may play lands from your graveyard.\n"},
    // R6a: a replacement line granted to another permanent.
    {"totem", "Name:Test Ward Totem\nManaCost:2\nTypes:Artifact\n"
              "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddReplacementEffect$ WardLine\n"
              "SVar:WardLine:Event$ DamageDone | ValidTarget$ You | Prevent$ True | "
              "Description$ Prevent that damage.\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Mind Aura", "Test Land Aura", "Test Bear"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (const char *name : {"Forest", "Test Bolt", "Test Relic", "Test Sac Relic", "Test Yard Mentor", "Test Station",
                             "Test Ward Totem"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class ContGrants3Test : public ::testing::Test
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

    bool automate = true;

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

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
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

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    /// Casts @p spell at @p target: puts it on the stack with an arrow and resolves it.
    Response::ResponseCode castAt(Server_Player *caster, const QString &spell, Server_Card *target)
    {
        Server_Card *onStack = put(caster, spell, ZoneNames::STACK);
        (void)arrow(caster, onStack, target); // an arrow to a face-down card is refused: the resolve then has no target
        return resolve(caster, onStack);
    }

    /// Enters a card from hand onto the battlefield by a move, as a client would, and returns it.
    Server_Card *enter(Server_Player *player, const QString &name)
    {
        Server_Card *card = put(player, name, ZoneNames::HAND);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        return player->getZones().value(ZoneNames::TABLE)->getCard(card->getId());
    }

    static Server_Card *offerOn(Server_Player *player)
    {
        for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }

    void settle()
    {
        GameEventStorage ges;
        game->recomputeStatics(ges);
        ges.sendToGame(game);
    }

    void attach(Server_Player *player, Server_Card *aura, Server_Card *host)
    {
        Command_AttachCard cmd;
        cmd.set_start_zone(ZoneNames::TABLE);
        cmd.set_card_id(aura->getId());
        cmd.set_target_player_id(host->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(ZoneNames::TABLE);
        cmd.set_target_card_id(host->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(player->cmdAttachCard(cmd, rc, ges), Response::RespOk);
        ges.sendToGame(game);
        settle();
    }

    static int onTable(const Server_Player *player)
    {
        return player->getZones().value(ZoneNames::TABLE)->getCards().size();
    }

    static void moveByHand(Server_Player *player, Server_Card *card, Server_Player *to, const char *zone)
    {
        Server_CardZone *from = card->getZone();
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        EXPECT_EQ(player->moveCard(ges, from, {&move}, to->getZones().value(zone), 0, 0), Response::RespOk);
        ges.sendToGame(player->getGame());
    }
};

TEST_F(ContGrants3Test, SupportCheck)
{
    rules::CardFace face;
    EXPECT_TRUE(rules::checkStaticLine(face, rules::ScriptAbility::parse(
                                                 "Mode$ Continuous | AffectedDefined$ Enchanted | GainControl$ You"))
                    .isEmpty());
    EXPECT_TRUE(rules::checkStaticLine(
                    face, rules::ScriptAbility::parse(
                              "Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Permanent | GainControl$ You"))
                    .isEmpty());
    // t8-358: the monarch form is run by the server (see train_t8_358_..._p3_test).
    EXPECT_TRUE(rules::checkStaticLine(
                    face, rules::ScriptAbility::parse(
                              "Mode$ Continuous | AffectedDefined$ Enchanted | GainControl$ Player.isMonarch"))
                    .isEmpty());
    EXPECT_FALSE(rules::checkStaticLine(
                     face, rules::ScriptAbility::parse(
                               "Mode$ Continuous | AffectedDefined$ Enchanted | GainControl$ Player.Opponent"))
                     .isEmpty());
    EXPECT_FALSE(rules::checkStaticLine(
                     face, rules::ScriptAbility::parse("Mode$ Continuous | Affected$ Creature | GainControl$ You"))
                     .isEmpty());
}

// EffectZone$ names the zone the line is hosted in, not the zone its affected cards are in; TopCardOfLibraryIs$ and
// SharedKeywordsZone$ are read by the keyword static.
TEST_F(ContGrants3Test, OffboardEffectZoneSupportCheck)
{
    rules::CardFace face;
    const auto reasons = [&](const char *line) {
        return rules::checkStaticLine(face, rules::ScriptAbility::parse(QString::fromLatin1(line)));
    };
    EXPECT_TRUE(
        reasons("Mode$ Continuous | Affected$ Creature | AddKeyword$ Flying | TopCardOfLibraryIs$ Creature").isEmpty());
    EXPECT_TRUE(
        reasons("Mode$ Continuous | Affected$ Creature | AddPower$ 1 | TopCardOfLibraryIs$ Creature").isEmpty());
    EXPECT_TRUE(reasons("Mode$ Continuous | AffectedDefined$ Self | AddKeyword$ Flying | SharedKeywordsZone$ "
                        "Graveyard | SharedRestrictions$ Creature")
                    .isEmpty());
    EXPECT_TRUE(reasons("Mode$ Continuous | Affected$ Creature.OppCtrl | RemoveKeyword$ Trample | CantHaveKeyword$ "
                        "Trample")
                    .isEmpty());
    EXPECT_TRUE(reasons("Mode$ Continuous | EffectZone$ Command | Affected$ Card | AffectedZone$ Hand | AddKeyword$ "
                        "Cycling:2")
                    .isEmpty());
    EXPECT_TRUE(reasons("Mode$ Continuous | EffectZone$ All | Affected$ Creature | AddKeyword$ Flying").isEmpty());
    EXPECT_TRUE(reasons("Mode$ Continuous | EffectZone$ Command | Affected$ Creature.YouCtrl | GainsAbilitiesOf$ "
                        "Creature")
                    .isEmpty());
    EXPECT_FALSE(reasons("Mode$ Continuous | EffectZone$ Hand | Affected$ Card | AffectedZone$ Hand | AddKeyword$ "
                         "Cycling:2")
                     .isEmpty());
    EXPECT_FALSE(reasons("Mode$ Continuous | AffectedDefined$ Self | AddKeyword$ Flying | SharedKeywordsZone$ "
                         "Library | SharedRestrictions$ Creature")
                     .isEmpty());
    // A protection the keyword walk carries is taken off like the printed one (automated by #2097).
    EXPECT_TRUE(reasons("Mode$ Continuous | Affected$ Creature | CantHaveKeyword$ Protection from black").isEmpty());
    EXPECT_TRUE(
        reasons("Mode$ Continuous | Affected$ Creature | CantHaveKeyword$ Protection:Player.Opponent:Protection from "
                "opponents")
            .isEmpty());
    // One it cannot read stays manual.
    EXPECT_FALSE(
        reasons("Mode$ Continuous | Affected$ Creature | CantHaveKeyword$ Protection:Creature.NotedType").isEmpty());
}

TEST_F(ContGrants3Test, TheAuraTakesTheEnchantedCreatureAndStaysAttached)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *aura = put(players[0], "Test Mind Aura", ZoneNames::TABLE);
    attach(players[0], aura, bear);
    EXPECT_EQ(onTable(players[1]), 0);
    ASSERT_EQ(onTable(players[0]), 2);
    EXPECT_EQ(bear->getZone()->getPlayer(), players[0]);
    EXPECT_EQ(aura->getParentCard(), bear);
}

TEST_F(ContGrants3Test, TheCreatureGoesBackWhenTheAuraLeaves)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *aura = put(players[0], "Test Mind Aura", ZoneNames::TABLE);
    attach(players[0], aura, bear);
    moveByHand(players[0], aura, players[0], ZoneNames::GRAVE);
    settle();
    EXPECT_EQ(bear->getZone()->getPlayer(), players[1]);
    EXPECT_EQ(onTable(players[0]), 0);
    EXPECT_EQ(onTable(players[1]), 1);
    // Nothing more happens on later recomputes.
    settle();
    EXPECT_EQ(onTable(players[1]), 1);
}

TEST_F(ContGrants3Test, AnUndoneAuraReturnsTheCreatureToTheHolderBeforeIt)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *aura = put(players[0], "Test Mind Aura", ZoneNames::TABLE);
    attach(players[0], aura, bear);
    // Undoing the cast takes the aura off the battlefield (to hand here): the creature goes back.
    moveByHand(players[0], aura, players[0], ZoneNames::HAND);
    settle();
    EXPECT_EQ(bear->getZone()->getPlayer(), players[1]);
    // A second aura from another player takes it again; it still ends at the first holder.
    Server_Card *second = put(players[2], "Test Mind Aura", ZoneNames::TABLE);
    attach(players[2], second, bear);
    EXPECT_EQ(bear->getZone()->getPlayer(), players[2]);
    moveByHand(players[2], second, players[2], ZoneNames::GRAVE);
    settle();
    EXPECT_EQ(bear->getZone()->getPlayer(), players[1]);
}

TEST_F(ContGrants3Test, TwoAurasEndingNewestFirstHandTheCreatureToTheOlderAura)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *first = put(players[0], "Test Mind Aura", ZoneNames::TABLE);
    attach(players[0], first, bear);
    Server_Card *second = put(players[2], "Test Mind Aura", ZoneNames::TABLE);
    attach(players[2], second, bear);
    EXPECT_EQ(bear->getZone()->getPlayer(), players[2]);
    // CR 613.7: the newer aura leaves; the older one still applies.
    moveByHand(players[2], second, players[2], ZoneNames::GRAVE);
    settle();
    EXPECT_EQ(bear->getZone()->getPlayer(), players[0]);
    moveByHand(players[0], first, players[0], ZoneNames::GRAVE);
    settle();
    EXPECT_EQ(bear->getZone()->getPlayer(), players[1]);
}

TEST_F(ContGrants3Test, TwoAurasEndingOldestFirstKeepTheCreatureWithTheNewerAura)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *first = put(players[0], "Test Mind Aura", ZoneNames::TABLE);
    attach(players[0], first, bear);
    Server_Card *second = put(players[2], "Test Mind Aura", ZoneNames::TABLE);
    attach(players[2], second, bear);
    moveByHand(players[0], first, players[0], ZoneNames::GRAVE);
    settle();
    EXPECT_EQ(bear->getZone()->getPlayer(), players[2]);
    moveByHand(players[2], second, players[2], ZoneNames::GRAVE);
    settle();
    EXPECT_EQ(bear->getZone()->getPlayer(), players[1]);
}

TEST_F(ContGrants3Test, AManualMoveBackIsNotStolenAgain)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *aura = put(players[0], "Test Mind Aura", ZoneNames::TABLE);
    attach(players[0], aura, bear);
    moveByHand(players[0], bear, players[1], ZoneNames::TABLE);
    settle();
    settle();
    EXPECT_EQ(onTable(players[1]), 1);
    EXPECT_EQ(onTable(players[0]), 1); // only the aura
}

TEST_F(ContGrants3Test, AnAffectedFilterThatDoesNotMatchTakesNothing)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *aura = put(players[0], "Test Land Aura", ZoneNames::TABLE);
    attach(players[0], aura, bear);
    EXPECT_EQ(onTable(players[1]), 1);
}

TEST_F(ContGrants3Test, NothingMovesWithAutomationOff)
{
    automate = false;
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *aura = put(players[0], "Test Mind Aura", ZoneNames::TABLE);
    attach(players[0], aura, bear);
    EXPECT_EQ(onTable(players[1]), 1);
}

// R6a: OriginalHost on a granted ability is the grantor, for Defined$ and for a cost part alike.
namespace
{
std::string grantKey(const Server_Card *grantor, const char *svar)
{
    return QStringLiteral("G:%1:%2:%3")
        .arg(grantor->getZone()->getPlayer()->getPlayerId())
        .arg(grantor->getId())
        .arg(QLatin1String(svar))
        .toStdString();
}

int p1p1(const Server_Card *card)
{
    return card->getCounters().value(card->counterIdForType(QStringLiteral("P1P1")), 0);
}

int lifeOf(const Server_Player *player)
{
    for (const Server_Counter *c : player->getCounters()) {
        if (c->getName() == QLatin1String("life")) {
            return c->getCount();
        }
    }
    return -1;
}
} // namespace

class ContGrants3R6aTest : public ContGrants3Test
{
protected:
    Response::ResponseCode activate(Server_Player *player,
                                    Server_Card *card,
                                    const std::string &key,
                                    bool payCost,
                                    Server_Card **token = nullptr)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_key(key);
        cmd.set_pay_cost(payCost);
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode code = player->cmdActivateAbility(cmd, rc, ges);
        ges.sendToGame(game);
        if (token) {
            *token = nullptr;
            for (Server_Card *c : player->getZones().value(ZoneNames::STACK)->getCards()) {
                if (c->isOfferedAbility()) {
                    *token = c;
                }
            }
        }
        return code;
    }

    /// Puts @p spell on @p caster's stack and draws its arrow at @p target, a player.
    static Response::ResponseCode boltAt(Server_Player *caster, const QString &spell, Server_Player *target)
    {
        Server_Card *card = put(caster, spell, ZoneNames::STACK);
        Command_CreateArrow cmd;
        cmd.set_start_player_id(caster->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(card->getId());
        cmd.set_target_player_id(target->getPlayerId());
        cmd.set_target_card_id(-1);
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode code = caster->cmdCreateArrow(cmd, rc, ges);
        if (code != Response::RespOk) {
            return code;
        }
        return resolve(caster, card);
    }
};

TEST_F(ContGrants3R6aTest, ADefinedOriginalHostActsOnTheGrantor)
{
    startGame();
    Server_Card *relic = put(players[0], "Test Relic", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *token = nullptr;
    ASSERT_EQ(activate(players[0], bear, grantKey(relic, "Mark"), false, &token), Response::RespOk);
    ASSERT_NE(token, nullptr);
    EXPECT_EQ(token->getOfferedTriggerSource(), bear);
    ASSERT_EQ(token->getOriginalHost(), relic);
    ASSERT_EQ(resolve(players[0], token), Response::RespOk);
    EXPECT_EQ(p1p1(relic), 1) << "OriginalHost is the grantor";
    EXPECT_EQ(p1p1(bear), 0) << "not the permanent that received the ability";
}

TEST_F(ContGrants3R6aTest, ACostNamingOriginalHostSacrificesTheGrantor)
{
    startGame();
    Server_Card *relic = put(players[0], "Test Sac Relic", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(activate(players[0], bear, grantKey(relic, "Pay"), true), Response::RespOk);
    EXPECT_EQ(relic->getZone()->getName(), ZoneNames::GRAVE) << "the grantor paid its own sacrifice cost";
    EXPECT_EQ(bear->getZone()->getName(), ZoneNames::TABLE);
}

TEST_F(ContGrants3R6aTest, AMayPlayStaticGrantedToAPermanentListsItsCards)
{
    startGame();
    Server_Card *mentor = put(players[0], "Test Yard Mentor", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *forest = put(players[0], "Forest", ZoneNames::GRAVE);
    const auto permissions = [&]() {
        return serverrules::playPermissionsOf(game, server.library, players[0]->getPlayerId());
    };
    bool listed = false;
    for (const serverrules::PlayPermission &p : permissions()) {
        listed = listed || (p.cardId == forest->getId() && p.zone == QLatin1String(ZoneNames::GRAVE) &&
                            p.sourceCardId == bear->getId());
    }
    EXPECT_TRUE(listed) << "the receiver's granted MayPlay covers the graveyard land";
    // The grant ends with the grantor.
    moveByHand(players[0], mentor, players[0], ZoneNames::GRAVE);
    for (const serverrules::PlayPermission &p : permissions()) {
        EXPECT_NE(p.cardId, forest->getId());
    }
}

TEST_F(ContGrants3R6aTest, AStationMayPlayGrantHoldsOnlyAtItsChargeThreshold)
{
    startGame();
    Server_Card *station = put(players[0], "Test Station", ZoneNames::TABLE);
    Server_Card *forest = put(players[0], "Forest", ZoneNames::GRAVE);
    const auto listed = [&]() {
        for (const serverrules::PlayPermission &p :
             serverrules::playPermissionsOf(game, server.library, players[0]->getPlayerId())) {
            if (p.cardId == forest->getId() && p.zone == QLatin1String(ZoneNames::GRAVE) &&
                p.sourceCardId == station->getId()) {
                return true;
            }
        }
        return false;
    };
    EXPECT_FALSE(listed());
    ASSERT_TRUE(station->setCounterByType(QStringLiteral("charge"), 1));
    EXPECT_TRUE(listed());
    ASSERT_TRUE(station->setCounterByType(QStringLiteral("charge"), 0));
    EXPECT_FALSE(listed());
}

TEST_F(ContGrants3R6aTest, ABoltToAPlayerDealsItsDamage)
{
    startGame();
    const int before = lifeOf(players[0]);
    ASSERT_EQ(boltAt(players[1], "Test Bolt", players[0]), Response::RespOk);
    EXPECT_EQ(lifeOf(players[0]), before - 3);
}

TEST_F(ContGrants3R6aTest, AGrantedReplacementPreventsDamageToItsController)
{
    startGame();
    put(players[0], "Test Ward Totem", ZoneNames::TABLE);
    put(players[0], "Test Bear", ZoneNames::TABLE); // the grant's receiver
    settle();
    const auto lookup = server.library.find(QStringLiteral("Test Ward Totem"));
    ASSERT_TRUE(lookup);
    const rules::CardFace &totemFace = lookup.script->faces[lookup.face];
    const rules::AbilityGrant grant = rules::AbilityGrant::parse(totemFace.statics.first(), totemFace);
    EXPECT_TRUE(grant.replacementStatics) << grant.unsupported.join(',').toStdString();
    const rules::ScriptAbility wardLine = rules::ScriptAbility::parse(totemFace.svars.value("WardLine"));
    const rules::ReplacementSpec wardSpec = rules::ReplacementSpec::parse(totemFace, wardLine);
    EXPECT_EQ(wardSpec.kind, rules::ReplacementSpec::DamagePrevention);
    EXPECT_TRUE(wardSpec.prevention.supported()) << wardSpec.prevention.reasons.join(',').toStdString();
    EXPECT_FALSE(serverrules::effectReplacementSources(game, server.library).isEmpty());
    const int before = lifeOf(players[0]);
    ASSERT_EQ(boltAt(players[1], "Test Bolt", players[0]), Response::RespOk);
    EXPECT_EQ(lifeOf(players[0]), before) << "the granted replacement prevented it";
}

} // namespace
