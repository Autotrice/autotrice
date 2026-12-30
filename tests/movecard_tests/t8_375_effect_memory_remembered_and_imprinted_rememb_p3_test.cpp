/** @file t8_375_effect_memory_remembered_and_imprinted_rememb_p3_test.cpp
 *  @brief Effect `RememberObjects$` player words (TargetedOrController, TargetedOwner, Caster): the support check no
 *         longer raises their `param:Effect.RememberObjects.*` reasons. Scripts are the Forge lines of the cards named.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/memory_spec.h>
#include <libcockatrice/rules/player_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_mode.h>
#include <libcockatrice/rules/triggers/damage_done.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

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

} // namespace

namespace
{

QStringList faceReasons(const QString &text)
{
    const rules::CardScript script = rules::CardScript::parse(text);
    QStringList all;
    for (const auto &face : script.faces) {
        for (const rules::AbilitySupport &a : rules::checkSupport(face).abilities) {
            all.append(a.reasons);
        }
    }
    return all;
}

bool anyContains(const QStringList &reasons, const QString &needle)
{
    for (const QString &r : reasons) {
        if (r.contains(needle)) {
            return true;
        }
    }
    return false;
}

// The Forge scripts of the two cards, verbatim (descriptions shortened).
const char *kFlames =
    "Name:Flames of the Blood Hand\nManaCost:2 R\nTypes:Instant\n"
    "A:SP$ DealDamage | ValidTgts$ Player,Planeswalker | TgtPrompt$ Select target player or planeswalker | NumDmg$ 4 | "
    "NoPrevention$ True | SubAbility$ PreventHealing | SpellDescription$ x\n"
    "SVar:PreventHealing:DB$ Effect | ReplacementEffects$ GainLifeEvent | RememberObjects$ TargetedOrController\n"
    "SVar:GainLifeEvent:Event$ GainLife | ValidPlayer$ Player.IsRemembered | Prevent$ True | Description$ x\n";
const char *kRebuke =
    "Name:Hellish Rebuke\nManaCost:2 B\nTypes:Instant\n"
    "A:SP$ Effect | StaticAbilities$ OppPerms | RememberObjects$ Caster & Valid Permanent.OppCtrl | SpellDescription$ "
    "x\n"
    "SVar:OppPerms:Mode$ Continuous | Affected$ Permanent.IsRemembered | AddTrigger$ DamageTrig | Description$ x\n"
    "SVar:DamageTrig:Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player.OriginalHostRemembered | "
    "Execute$ TrigSac | TriggerDescription$ x\n"
    "SVar:TrigSac:DB$ Sacrifice | SubAbility$ DBLoseLife\n"
    "SVar:DBLoseLife:DB$ LoseLife | Defined$ TriggeredSourceController | LifeAmount$ 2\n";

} // namespace

TEST(EffectMemoryRememberedP3, FlamesOfTheBloodHandHasNoReasons)
{
    const QStringList reasons = faceReasons(QString::fromUtf8(kFlames));
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(", ").toStdString();
}

TEST(EffectMemoryRememberedP3, HellishRebukeHasNoReasons)
{
    const QStringList reasons = faceReasons(QString::fromUtf8(kRebuke));
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(", ").toStdString();
}

TEST(EffectMemoryRememberedP3, CasterIsOnlyReadInsideRememberObjects)
{
    EXPECT_EQ(rules::PlayerSpec::parse(QStringLiteral("Caster")).kind, rules::PlayerSpec::Kind::Unsupported);
    const auto parts = rules::rememberObjectParts(QStringLiteral("Caster & Valid Permanent.OppCtrl"));
    ASSERT_EQ(parts.size(), 2);
    EXPECT_TRUE(parts[0].player);
    EXPECT_EQ(rules::PlayerSpec::parse(parts[0].form).kind, rules::PlayerSpec::Kind::You);
}

TEST(EffectMemoryRememberedP3, ReflectorMageTargetedAndOwnerStaysRefused)
{
    const QStringList reasons = faceReasons(QStringLiteral(
        "Name:Test Mage\nManaCost:1 W U\nTypes:Creature Human Wizard\nPT:2/3\n"
        "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ "
        "TrigChangeZone\n"
        "SVar:TrigChangeZone:DB$ ChangeZone | ValidTgts$ Creature.OppCtrl | Origin$ Battlefield | "
        "Destination$ Hand | SubAbility$ DBEffect\n"
        "SVar:DBEffect:DB$ Effect | RememberObjects$ Targeted & TargetedOwner | StaticAbilities$ CantCast | "
        "Duration$ UntilYourNextTurn\n"
        "SVar:CantCast:Mode$ CantBeCast | ValidCard$ Card.sameName | Caster$ Player.IsRemembered | Description$ x\n"));
    // The target card has moved (or ceased to exist, for a token) before the Effect snapshots it, and the cast
    // restriction reads only live remembered cards: the combined form stays manual.
    EXPECT_TRUE(anyContains(reasons, QStringLiteral("RememberObjects"))) << reasons.join(", ").toStdString();
}

namespace
{

const char *kPlay[][2] = {
    {"flames", kFlames},
    {"rebuke", kRebuke},
    {"gain", "Name:Test Gain Three\nManaCost:1 W\nTypes:Sorcery\nA:SP$ GainLife | Defined$ You | LifeAmount$ 3\n"},
    {"pinger", "Name:Test Pinger\nManaCost:1\nTypes:Creature Wizard\nPT:1/1\n"
               "A:AB$ DealDamage | Cost$ 0 | Defined$ Player.Opponent | NumDmg$ 1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Flames of the Blood Hand", "Hellish Rebuke", "Test Gain Three", "Test Pinger"}) {
        for (int i = 0; i < 3; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class P3PlayTest : public ::testing::Test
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
        for (const auto &[path, text] : kPlay) {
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

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static int life(const Server_Player *player)
    {
        return player->getLifeTotal();
    }

    /// @p caster casts @p name at player @p target and resolves it.
    void castAt(Server_Player *caster, const QString &name, Server_Player *target)
    {
        Server_Card *spell = put(caster, name, ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        Command_CreateArrow arrow;
        arrow.set_start_player_id(caster->getPlayerId());
        arrow.set_start_zone(ZoneNames::STACK);
        arrow.set_start_card_id(spell->getId());
        arrow.set_target_player_id(target->getPlayerId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(caster->cmdCreateArrow(arrow, rc, ges), Response::RespOk);
        ASSERT_EQ(resolve(caster, spell, ges), Response::RespOk);
    }

    void gainThree(Server_Player *who)
    {
        GameEventStorage ges;
        ASSERT_EQ(resolve(who, put(who, QStringLiteral("Test Gain Three"), ZoneNames::STACK), ges), Response::RespOk);
    }

    int offersFor(Server_Player *player)
    {
        int n = 0;
        for (const Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            n += card->isOfferedTrigger() ? 1 : 0;
        }
        return n;
    }
};

TEST_F(P3PlayTest, FlamesStopsTheTargetGainingLifeThisTurnAndOthersStillGain)
{
    startGame();
    castAt(players[0], QStringLiteral("Flames of the Blood Hand"), players[1]);
    EXPECT_EQ(life(players[1]), 36);
    gainThree(players[1]);
    EXPECT_EQ(life(players[1]), 36); // "that player gains no life instead"
    gainThree(players[2]);
    EXPECT_EQ(life(players[2]), 43); // another player is not the remembered one
    gainThree(players[0]);
    EXPECT_EQ(life(players[0]), 43);
}

TEST_F(P3PlayTest, FlamesUndoGivesTheTargetItsLifeGainBack)
{
    startGame();
    castAt(players[0], QStringLiteral("Flames of the Blood Hand"), players[1]);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40);
    gainThree(players[1]);
    EXPECT_EQ(life(players[1]), 43);
}

TEST_F(P3PlayTest, HellishRebukeOnlyTheCasterDamagedByAGrantedPermanentOffersTheTrigger)
{
    startGame();
    Server_Card *pinger = put(players[1], QStringLiteral("Test Pinger"));
    ASSERT_NE(pinger, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], QStringLiteral("Hellish Rebuke"), ZoneNames::STACK), ges),
              Response::RespOk);
    Command_ActivateAbility activate;
    activate.set_card_id(pinger->getId());
    activate.set_ability_index(0);
    activate.set_pay_cost(false);
    ResponseContainer rc(0);
    ASSERT_EQ(players[1]->cmdActivateAbility(activate, rc, ges), Response::RespOk);
    Server_Card *token = nullptr;
    for (Server_Card *card : zone(players[1], ZoneNames::STACK)->getCards()) {
        token = card;
    }
    ASSERT_NE(token, nullptr);
    ASSERT_EQ(resolve(players[1], token, ges), Response::RespOk);
    EXPECT_EQ(life(players[0]), 39);
    EXPECT_EQ(life(players[2]), 39);
    // The one trigger is the caster's damage; the other damaged player (players[2]) did not cast Hellish Rebuke.
    EXPECT_EQ(offersFor(players[1]), 1);
    EXPECT_EQ(offersFor(players[0]) + offersFor(players[2]), 0);
}

} // namespace

TEST(EffectMemoryRememberedP3, DamagePartyOriginalHostRememberedReadsItsFact)
{
    const rules::TriggerSpec spec = rules::TriggerSpec::parse(rules::ScriptAbility::parse(
        QStringLiteral("Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player.OriginalHostRemembered | "
                       "Execute$ X")));
    EXPECT_TRUE(spec.unsupported.isEmpty()) << spec.unsupported.join(", ").toStdString();
    rules::DamagePlayerFacts facts;
    EXPECT_FALSE(spec.damageDone.target.acceptsPlayer(facts));
    facts.originalHostRemembered = true;
    EXPECT_TRUE(spec.damageDone.target.acceptsPlayer(facts));
}
