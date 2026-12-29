/** @file activation_once_boast_test.cpp
 *  @brief `Boast$`, `GameActivationLimit$ 1` and `ActivationPhases$` / `ActivationFirstCombat$` on activated abilities.
 *         The sample cards carry their Forge scripts; the "Test" cards are made up.
 *         Grouped test: the shared `RNG_Abstract *rng = nullptr;` comes from the group; undo of these
 *         activations is covered by the undo suites (activation_undo_triggers_test).
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_capabilities.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_card_support.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/ability_grant.h>
#include <libcockatrice/rules/card_script_library.h>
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
    bool hasLibrary = true;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return hasLibrary ? &library : nullptr;
    }
};

const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"arni", "Name:Test Creature Alpha\nManaCost:2 R\nTypes:Legendary Creature Human Berserker\nPT:3/3\nK:Haste\n"
             "A:AB$ Animate | Cost$ 1 | Power$ Y | Boast$ True | StackDescription$ SpellDescription | "
             "SpellDescription$ Base power.\n"
             "SVar:Y:SVar$X/Plus.1\nSVar:X:Count$Valid Creature.Other+YouCtrl$GreatestCardPower\n"},
    {"goldmaw", "Name:Test Creature Bravo\nManaCost:2 W\nTypes:Creature Dwarf Warrior\nPT:2/3\n"
                "A:AB$ Tap | Cost$ 1 W | ValidTgts$ Creature | Boast$ True | SpellDescription$ Tap target creature.\n"},
    {"valkyrie", "Name:Test Creature Charlie\nManaCost:2 B B\nTypes:Creature Angel Berserker\nPT:4/3\n"
                 "A:AB$ Sacrifice | Cost$ 1 B Sac<1/Creature> | SacValid$ Creature,Planeswalker | Boast$ True | "
                 "Defined$ Player.Opponent | SpellDescription$ Each opponent sacrifices.\n"},
    {"angus", "Name:Test Creature Delta\nManaCost:G W U\nTypes:Legendary Creature Human Cleric\nPT:2/2\n"
              "A:AB$ Fog | Cost$ G W U T | ActivationPhases$ Upkeep->Declare Blockers | ActivationFirstCombat$ True | "
              "SpellDescription$ Prevent all combat damage.\n"},
    {"desert",
     "Name:Test Land Echo\nTypes:Land Desert\n"
     "A:AB$ Mana | Cost$ T | Produced$ C\n"
     "A:AB$ DealDamage | Cost$ T | ValidTgts$ Creature.attacking | NumDmg$ 1 | ActivationPhases$ EndCombat\n"},
    {"librarian",
     "Name:Test Creature Foxtrot\nManaCost:G\nTypes:Creature Human\nPT:1/1\n"
     "A:AB$ Animate | Cost$ 3 G | GameActivationLimit$ 1 | Types$ Werewolf | RemoveCreatureTypes$ True | "
     "Duration$ Permanent | SubAbility$ DBCounter | SpellDescription$ Becomes a Werewolf.\n"
     "SVar:DBCounter:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 2 | SubAbility$ DBDraw\n"
     "SVar:DBDraw:DB$ Draw\n"},
    {"veteran", "Name:Test Veteran\nManaCost:2 W\nTypes:Creature Test\nPT:2/2\n"
                "A:AB$ GainLife | Cost$ T | LifeAmount$ 1 | ActivationPhases$ Upkeep->BeginCombat | "
                "ActivationFirstCombat$ True\n"},
    {"watcher", "Name:Test Watcher\nManaCost:1 W\nTypes:Creature Test\nPT:1/1\n"
                "T:Mode$ AbilityCast | ValidActivatingPlayer$ You | ValidSA$ Activated.Exhaust | "
                "TriggerZones$ Battlefield | Execute$ TrigLife\n"
                "SVar:TrigLife:DB$ GainLife | LifeAmount$ 2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Creature Alpha", "Test Creature Bravo", "Test Creature Charlie", "Test Creature Delta",
          "Test Land Echo", "Test Creature Foxtrot", "Test Veteran", "Test Watcher"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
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

    static QString reasonOf(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
    {
        const auto notices = noticesOf(ges, type);
        return notices.isEmpty() ? QString() : QString::fromStdString(notices.first().reason());
    }
};

class ActivateTest : public ActivateAbilityTest
{
protected:
    Response::ResponseCode
    activate(Server_Card *card, int index, GameEventStorage &ges, bool payCost = false, Server_Player *who = nullptr)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        cmd.set_ability_index(index);
        cmd.set_pay_cost(payCost);
        ResponseContainer rc(0);
        return (who ? who : players[0])->cmdActivateAbility(cmd, rc, ges);
    }

    Response::ResponseCode resolve(Server_Card *token, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(token->getId());
        ResponseContainer rc(0);
        return players[0]->cmdResolveCard(cmd, rc, ges);
    }

    Server_Card *stackTop()
    {
        const QList<Server_Card *> cards = zone(players[0], ZoneNames::STACK)->getCards();
        return cards.isEmpty() ? nullptr : cards.last();
    }
};

class OnceBoastTest : public ActivateTest
{
protected:
    Response::ResponseCode tryActivate(Server_Card *card, int index)
    {
        GameEventStorage ges;
        return activate(card, index, ges);
    }

    void finish(Server_Card *token)
    {
        GameEventStorage ges;
        ASSERT_EQ(resolve(token, ges), Response::RespOk);
    }

    void move(Server_Card *card, const char *from, const char *to)
    {
        CardToMove what;
        what.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], from), {&what}, zone(players[0], to), 0, 0),
                  Response::RespOk);
    }

    void attackWith(Server_Card *card, bool remove = false)
    {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_defender_player_id(players[1]->getPlayerId());
        cmd.set_defender_card_id(-1);
        cmd.set_force(true);
        cmd.set_remove(remove);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdDeclareAttacker(cmd, rc, ges), Response::RespOk);
    }

    void toPhaseOfMyTurn(int phase)
    {
        if (game->getActivePlayer() != players[0]->getPlayerId()) {
            game->setActivePlayer(players[0]->getPlayerId()); // starts a turn, even for the same player
        }
        game->setActivePhase(phase);
    }
};

rules::FaceSupport supportOf(const QString &lines)
{
    const rules::CardScript script =
        rules::CardScript::parse(QStringLiteral("Name:Sample\nManaCost:1\nTypes:Creature Test\nPT:1/1\n") + lines);
    return rules::checkSupport(script.faces.first());
}

TEST(ActivationRestrictionSupport, ReadableValuesAreAutomatedOnAPrintedAbility)
{
    for (const char *param :
         {"Boast$ True", "GameActivationLimit$ 1", "ActivationPhases$ EndCombat", "ActivationPhases$ Declare Attackers",
          "ActivationPhases$ Upkeep->BeginCombat | ActivationFirstCombat$ True",
          // The end step and cleanup share the server's last phase, so the range reads as one phase.
          "ActivationPhases$ Main2->Cleanup"}) {
        const auto s = supportOf(QStringLiteral("A:AB$ GainLife | Cost$ 1 | LifeAmount$ 1 | %1\n").arg(param));
        ASSERT_EQ(s.abilities.size(), 1);
        EXPECT_TRUE(s.abilities[0].supported) << param << ": " << s.abilities[0].reasons.join(", ").toStdString();
    }
}

TEST(ActivationRestrictionSupport, UnreadableValuesStayManual)
{
    for (const char *param :
         {"Boast$ Maybe", "GameActivationLimit$ 2", "GameActivationLimit$ X", "ActivationPhases$ Sometime",
          "ActivationPhases$ Main2->Upkeep", "ActivationFirstCombat$ True"}) {
        const auto s = supportOf(QStringLiteral("A:AB$ GainLife | Cost$ 1 | LifeAmount$ 1 | %1\n").arg(param));
        ASSERT_EQ(s.abilities.size(), 1);
        EXPECT_FALSE(s.abilities[0].supported) << param;
    }
}

TEST(ActivationRestrictionSupport, SpellsTriggersAndGrantedLinesStayManual)
{
    // ActivationPhases$ on a spell is judged at the cast step (H4c); the once-per-game and boast words are not.
    EXPECT_FALSE(supportOf("A:SP$ GainLife | LifeAmount$ 1 | Boast$ True\n").abilities[0].supported);
    EXPECT_FALSE(supportOf("A:SP$ GainLife | LifeAmount$ 1 | GameActivationLimit$ 1\n").abilities[0].supported);
    // #2513 reads a trigger's whole-number GameActivationLimit$ (offered N times a game); other values stay manual.
    const auto trigger = [](const char *limit) {
        return supportOf(QStringLiteral("T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | "
                                        "ValidCard$ Card.Self | Execute$ Trig | GameActivationLimit$ %1\n"
                                        "SVar:Trig:DB$ GainLife | LifeAmount$ 1\n")
                             .arg(QLatin1String(limit)))
            .abilities[0];
    };
    EXPECT_TRUE(trigger("1").supported) << trigger("1").reasons.join(", ").toStdString();
    EXPECT_FALSE(trigger("X").supported);
    EXPECT_TRUE(trigger("X").reasons.contains(QStringLiteral("trigger-param:ChangesZone.GameActivationLimit")))
        << trigger("X").reasons.join(", ").toStdString();
    const auto link = rules::ScriptAbility::parse(QStringLiteral("DB$ GainLife | LifeAmount$ 1 | Boast$ True"));
    EXPECT_FALSE(rules::checkAbilityLink(link).isEmpty());
    const auto granted = [](const QString &param) {
        const rules::CardScript script = rules::CardScript::parse(
            QStringLiteral("Name:Sample\nManaCost:1\nTypes:Enchantment\n"
                           "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddAbility$ Gain\n"
                           "SVar:Gain:AB$ GainLife | Cost$ 1 | LifeAmount$ 1%1\n")
                .arg(param));
        const rules::CardFace &face = script.faces.first();
        return rules::AbilityGrant::parse(face.statics.first(), face).activatedAbilities.size();
    };
    EXPECT_EQ(granted(QString()), 1);
    // #2469 offers a granted once-per-game ability and marks its key when it is activated.
    EXPECT_EQ(granted(QStringLiteral(" | GameActivationLimit$ 1")), 1);
    for (const char *param : {" | Boast$ True", " | ActivationPhases$ Upkeep",
                              " | ActivationPhases$ Upkeep | ActivationFirstCombat$ True"}) {
        EXPECT_EQ(granted(QString::fromLatin1(param)), 0) << param;
    }
}

TEST_F(OnceBoastTest, TheSampleCardsAreAutomated)
{
    const std::pair<const char *, int> samples[] = {{"Test Creature Alpha", 0},   {"Test Creature Bravo", 0},
                                                    {"Test Creature Charlie", 0}, {"Test Creature Delta", 0},
                                                    {"Test Land Echo", 1},        {"Test Creature Foxtrot", 0}};
    for (const auto &[name, index] : samples) {
        Response_CardSupport info;
        ASSERT_TRUE(serverrules::describeCardSupport(&server.library, QString::fromLatin1(name), QString(), info));
        ASSERT_GT(info.abilities_size(), index);
        EXPECT_TRUE(info.abilities(index).automated()) << name;
    }
}

TEST_F(OnceBoastTest, BoastNeedsAnAttackAndRunsOncePerTurn)
{
    startGame();
    Server_Card *arni = put(players[0], QStringLiteral("Test Creature Alpha"));
    put(players[0], QStringLiteral("Test Watcher"));
    toPhaseOfMyTurn(5);
    EXPECT_EQ(tryActivate(arni, 0), Response::RespContextError);
    attackWith(arni);
    EXPECT_EQ(tryActivate(arni, 0), Response::RespOk); // the refusal above used nothing up
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1);
    finish(stackTop()); // the resolver takes the Boast line too
    EXPECT_EQ(tryActivate(arni, 0), Response::RespContextError);
    toPhaseOfMyTurn(9);
    GameEventStorage again;
    EXPECT_EQ(activate(arni, 0, again), Response::RespContextError);
    EXPECT_TRUE(reasonOf(again, Event_GameLogNotice::RESOLVE_REFUSED).contains(QStringLiteral("already boasted")));
    game->nextTurn();
    toPhaseOfMyTurn(5);
    EXPECT_EQ(tryActivate(arni, 0), Response::RespContextError); // last turn's attack doesn't count
    attackWith(arni);
    EXPECT_EQ(tryActivate(arni, 0), Response::RespOk);
}

TEST_F(OnceBoastTest, AnotherCreaturesOrAWithdrawnAttackDoesNotLetItBoast)
{
    startGame();
    Server_Card *arni = put(players[0], QStringLiteral("Test Creature Alpha"));
    Server_Card *other = put(players[0], QStringLiteral("Test Watcher"));
    toPhaseOfMyTurn(5);
    attackWith(other);
    EXPECT_EQ(tryActivate(arni, 0), Response::RespContextError);
    attackWith(arni);
    attackWith(arni, true);
    EXPECT_EQ(tryActivate(arni, 0), Response::RespContextError);
}

TEST_F(OnceBoastTest, TakingTheBoastBackGivesTheUseBack)
{
    startGame();
    Server_Card *arni = put(players[0], QStringLiteral("Test Creature Alpha"));
    toPhaseOfMyTurn(5);
    attackWith(arni);
    ASSERT_EQ(tryActivate(arni, 0), Response::RespOk);
    move(stackTop(), ZoneNames::STACK, ZoneNames::GRAVE);
    EXPECT_EQ(tryActivate(arni, 0), Response::RespOk);
}

TEST_F(OnceBoastTest, AOncePerGameAbilityComesBackOnlyWithANewObject)
{
    startGame();
    Server_Card *card = put(players[0], QStringLiteral("Test Creature Foxtrot"));
    ASSERT_EQ(tryActivate(card, 0), Response::RespOk);
    move(stackTop(), ZoneNames::STACK, ZoneNames::GRAVE); // taken back: the use is given back
    ASSERT_EQ(tryActivate(card, 0), Response::RespOk);
    finish(stackTop());
    EXPECT_EQ(tryActivate(card, 0), Response::RespContextError);
    game->nextTurn();
    game->nextTurn();
    EXPECT_EQ(tryActivate(card, 0), Response::RespContextError);
    move(card, ZoneNames::TABLE, ZoneNames::HAND);
    EXPECT_EQ(tryActivate(put(players[0], QStringLiteral("Test Creature Foxtrot")), 0), Response::RespOk);
}

TEST_F(OnceBoastTest, ThePhaseWindowIsEnforced)
{
    startGame();
    Server_Card *desert = put(players[0], QStringLiteral("Test Land Echo"));
    Server_Card *angus = put(players[0], QStringLiteral("Test Creature Delta"));
    for (int phase = 0; phase <= 10; ++phase) {
        toPhaseOfMyTurn(phase);
        EXPECT_EQ(tryActivate(desert, 1), phase == 8 ? Response::RespOk : Response::RespContextError) << phase;
        EXPECT_EQ(tryActivate(angus, 0), phase >= 1 && phase <= 6 ? Response::RespOk : Response::RespContextError)
            << phase;
    }
}

TEST_F(OnceBoastTest, AFirstCombatWindowClosesOnceAnAttackWasMade)
{
    startGame();
    Server_Card *veteran = put(players[0], QStringLiteral("Test Veteran"));
    Server_Card *angus = put(players[0], QStringLiteral("Test Creature Delta"));
    toPhaseOfMyTurn(4);
    EXPECT_EQ(tryActivate(veteran, 0), Response::RespOk);
    toPhaseOfMyTurn(5);
    attackWith(angus);
    EXPECT_EQ(tryActivate(angus, 0), Response::RespOk); // this combat's own attack
    toPhaseOfMyTurn(8);
    toPhaseOfMyTurn(4); // a second combat
    EXPECT_EQ(tryActivate(veteran, 0), Response::RespContextError);
    EXPECT_EQ(tryActivate(angus, 0), Response::RespContextError);
}

} // namespace
