/** @file t6_tgt_constraints_b_test.cpp
 *  @brief t6-tgt-constraints-b: shared target constraints read once per API. A Branch carries its TargetType$ to the
 *         target carrier, and a targeted ChangeZone reads MaxTotalTargetPower$, TargetsWithSameCreatureType$ and
 *         TargetsWithDifferentNames$ when the targets are read (the support check and the resolver agree).
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_effect_statics.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

class LowestRng : public RNG_Abstract
{
public:
    int calls = 0; ///< how often something drew a number (a shuffle draws one per card)
    unsigned int rand(int min, int) override
    {
        ++calls;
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
    {"cub", "Name:Test Cub\nManaCost:G\nTypes:Creature Bear\nPT:1/1\n"},
    {"zombie", "Name:Test Zombie\nManaCost:1 B\nTypes:Creature Zombie\nPT:1/1\n"},
    {"imp", "Name:Test Imp\nManaCost:B\nTypes:Creature Imp\nPT:1/1\n"},
    {"power", "Name:Test Power\nManaCost:B\nTypes:Sorcery\n"
              "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | TargetMin$ 0 | TargetMax$ 3 | "
              "MaxTotalTargetPower$ 3 | ValidTgts$ Creature.YouOwn\n"},
    {"sametype", "Name:Test SameType\nManaCost:B\nTypes:Sorcery\n"
                 "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Hand | TargetMin$ 2 | TargetMax$ 2 | "
                 "TargetsWithSameCreatureType$ True | ValidTgts$ Creature.YouOwn\n"},
    {"diffnames", "Name:Test DiffNames\nManaCost:B\nTypes:Sorcery\n"
                  "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Hand | TargetMin$ 0 | TargetMax$ 3 | "
                  "TargetsWithDifferentNames$ True | ValidTgts$ Creature.YouOwn\n"},
    {"shifter", "Name:Test Shifter\nManaCost:1\nTypes:Creature Shapeshifter\nPT:1/1\nK:Changeling\n"},
    {"wizard", "Name:Test Wizard\nManaCost:U\nTypes:Creature Wizard\nPT:1/1\n"},
    {"goblin", "Name:Test Goblin\nManaCost:R\nTypes:Creature Goblin\nPT:1/1\n"},
    {"sametypecounter", "Name:Test SameTypeCounter\nManaCost:B\nTypes:Sorcery\n"
                        "A:SP$ PutCounter | ValidTgts$ Creature | TgtZone$ Graveyard | TargetMin$ 2 | TargetMax$ 3 | "
                        "TargetsWithSameCreatureType$ True | CounterType$ P1P1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Power", "Test SameType", "Test DiffNames", "Test SameTypeCounter", "Test Shifter", "Test Wizard",
          "Test Goblin", "Test Imp", "Test Cub", "Test Bear", "Test Zombie"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T6TgtConstraintsBTest : public ::testing::Test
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
                QSet<const Server_Card *> before;
                for (const Server_Card *each : to->getCards()) {
                    before.insert(each);
                }
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                for (Server_Card *each : to->getCards()) { // a graveyard may take the new card at either end
                    if (!before.contains(each)) {
                        return each;
                    }
                }
                return nullptr;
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

    /// Casts @p spell at the @p targets: on the stack with one arrow each, then resolves it.
    Response::ResponseCode castAtAll(Server_Player *caster, const QString &spell, const QList<Server_Card *> &targets)
    {
        Server_Card *onStack = put(caster, spell, ZoneNames::STACK);
        for (Server_Card *target : targets) {
            EXPECT_EQ(arrow(caster, onStack, target), Response::RespOk);
        }
        lastSpell = onStack;
        return resolve(caster, onStack);
    }

    Server_Card *lastSpell = nullptr;

    static QString zoneOf(const Server_Card *card)
    {
        return card->getZone()->getName();
    }
};

/// Every reason a face reports: the static/replacement vetoes and each ability's own.
QStringList faceReasons(const rules::CardFace &face)
{
    const rules::FaceSupport support = rules::checkSupport(face);
    QStringList out = support.vetoReasons;
    for (const rules::AbilitySupport &ability : support.abilities) {
        out.append(ability.reasons);
    }
    return out;
}

bool faceSupported(const rules::CardFace &face)
{
    const rules::FaceSupport support = rules::checkSupport(face);
    if (!support.vetoReasons.isEmpty() || support.abilities.isEmpty()) {
        return false;
    }
    for (const rules::AbilitySupport &ability : support.abilities) {
        if (!ability.supported) {
            return false;
        }
    }
    return true;
}

} // namespace

// The three target constraints are read on a targeted ChangeZone; unreadable values, ChangeZoneAll and other APIs
// stay manual.
TEST_F(T6TgtConstraintsBTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    for (const char *line : {"DB$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | TargetMin$ 0 | "
                             "TargetMax$ 3 | MaxTotalTargetPower$ 3 | ValidTgts$ Creature.YouOwn",
                             "DB$ ChangeZone | Origin$ Graveyard | Destination$ Hand | TargetMin$ 2 | TargetMax$ 2 | "
                             "TargetsWithSameCreatureType$ True | ValidTgts$ Creature.YouOwn",
                             "DB$ ChangeZone | Origin$ Graveyard | Destination$ Hand | TargetMin$ 0 | TargetMax$ 3 | "
                             "TargetsWithDifferentNames$ True | ValidTgts$ Creature.YouOwn"}) {
        EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(QString::fromLatin1(line))), QStringList{}) << line;
    }
    // An unreadable power limit refuses.
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ ChangeZone | Origin$ Graveyard | Destination$ "
                                                       "Battlefield | ValidTgts$ Creature | MaxTotalTargetPower$ Foo"))
                     .isEmpty());
    // Untargeted uses, ChangeZoneAll and other APIs stay manual.
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ ChangeZone | Origin$ Graveyard | Destination$ Hand | "
                                                       "ChangeType$ Creature | MaxTotalTargetPower$ 3"))
                     .isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ ChangeZoneAll | Origin$ Graveyard | Destination$ Hand | "
                                                       "ChangeType$ Creature | TargetsWithSameCreatureType$ True"))
                     .isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ Destroy | ValidTgts$ Creature | TargetMax$ 2 | "
                                                       "TargetsWithDifferentNames$ True"))
                     .isEmpty());
    // The sample scripts that use them.
    for (const char *name : {"Test Power", "Test SameType", "Test DiffNames"}) {
        const auto lookup = server.library.find(QString::fromLatin1(name));
        ASSERT_TRUE(lookup) << name;
        for (const rules::AbilitySupport &ability : rules::checkSupport(lookup.script->faces[lookup.face]).abilities) {
            EXPECT_TRUE(ability.supported) << name << ": " << ability.reasons.join(',').toStdString();
        }
    }
}

// A Branch hands its TargetType$ to the carrier link that picks its one target, so the shared reader judges it there.
TEST(T6TgtConstraintsB, BranchCarriesItsTargetType)
{
    const QString head = QStringLiteral("Name:Test\nManaCost:1 U\nTypes:Instant\n");
    const QString tail = QStringLiteral("SVar:X:Count$Valid Creature.OppCtrl\n"
                                        "SVar:T1:DB$ Counter | Defined$ Targeted\n"
                                        "SVar:T2:DB$ Counter | Defined$ Targeted\n");
    const QString good =
        head +
        QStringLiteral("A:SP$ Branch | BranchConditionSVar$ X | BranchConditionSVarCompare$ GE1 | "
                       "TargetType$ Spell | TgtZone$ Stack | ValidTgts$ Creature | TrueSubAbility$ T1 | "
                       "FalseSubAbility$ T2\n") +
        tail;
    EXPECT_TRUE(faceSupported(rules::CardScript::parse(good).faces[0]))
        << faceReasons(rules::CardScript::parse(good).faces[0]).join(", ").toStdString();
    // A dotted TargetType: only "with one or more targets" (Wyll's Reversal) is enforced on the carrier's stack pick.
    const auto dotted = [&head, &tail](const QString &type) {
        const QString text = head +
                             QStringLiteral("A:SP$ Branch | BranchConditionSVar$ X | BranchConditionSVarCompare$ GE1 | "
                                            "TargetType$ %1 | TgtZone$ Stack | ValidTgts$ Card | "
                                            "TrueSubAbility$ T1 | FalseSubAbility$ T2\n")
                                 .arg(type) +
                             tail;
        return rules::CardScript::parse(text).faces[0];
    };
    const rules::CardFace anyTargets = dotted(QStringLiteral("SpellAbility.numTargets GE1"));
    EXPECT_TRUE(faceSupported(anyTargets)) << faceReasons(anyTargets).join(", ").toStdString();
    EXPECT_FALSE(faceSupported(dotted(QStringLiteral("SpellAbility.numTargets GE2"))));
    EXPECT_FALSE(faceSupported(dotted(QStringLiteral("Spell.numTargets GE1"))));
}

TEST_F(T6TgtConstraintsBTest, MaxTotalTargetPowerAtTheLimitMoves)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *imp = put(p, QStringLiteral("Test Imp"), ZoneNames::GRAVE);   // 1
    Server_Card *bear = put(p, QStringLiteral("Test Bear"), ZoneNames::GRAVE); // 2
    ASSERT_TRUE(imp && bear);
    ASSERT_EQ(castAtAll(p, QStringLiteral("Test Power"), {imp, bear}), Response::RespOk); // 1 + 2 = 3
    EXPECT_EQ(zoneOf(imp), QString(ZoneNames::TABLE));
    EXPECT_EQ(zoneOf(bear), QString(ZoneNames::TABLE));
}

TEST_F(T6TgtConstraintsBTest, MaxTotalTargetPowerOverTheLimitMovesNothing)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bear = put(p, QStringLiteral("Test Bear"), ZoneNames::GRAVE);     // 2
    Server_Card *bear2 = put(p, QStringLiteral("Test Bear"), ZoneNames::GRAVE);    // 2
    Server_Card *zombie = put(p, QStringLiteral("Test Zombie"), ZoneNames::GRAVE); // 1
    ASSERT_TRUE(bear && bear2 && zombie);
    (void)castAtAll(p, QStringLiteral("Test Power"), {bear, bear2, zombie}); // 5 over 3
    EXPECT_EQ(zoneOf(bear), QString(ZoneNames::GRAVE));
    EXPECT_EQ(zoneOf(bear2), QString(ZoneNames::GRAVE));
    EXPECT_EQ(zoneOf(zombie), QString(ZoneNames::GRAVE));
    EXPECT_TRUE(p->getZones().value(ZoneNames::TABLE)->getCards().isEmpty());
    EXPECT_EQ(zoneOf(lastSpell), QString(ZoneNames::STACK)) << "refused: the spell stays on the stack";
}

TEST_F(T6TgtConstraintsBTest, UndoPutsEverythingBack)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *imp = put(p, QStringLiteral("Test Imp"), ZoneNames::GRAVE);
    Server_Card *bear = put(p, QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    ASSERT_TRUE(imp && bear);
    ASSERT_EQ(castAtAll(p, QStringLiteral("Test Power"), {imp, bear}), Response::RespOk);
    ASSERT_EQ(p->getZones().value(ZoneNames::TABLE)->getCards().size(), 2);
    ASSERT_EQ(undoResolve(p), Response::RespOk);
    EXPECT_TRUE(p->getZones().value(ZoneNames::TABLE)->getCards().isEmpty());
    EXPECT_EQ(p->getZones().value(ZoneNames::GRAVE)->getCards().size(), 2);
}

TEST_F(T6TgtConstraintsBTest, TargetsWithSameCreatureType)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bear = put(p, QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    Server_Card *cub = put(p, QStringLiteral("Test Cub"), ZoneNames::GRAVE);
    Server_Card *imp = put(p, QStringLiteral("Test Imp"), ZoneNames::GRAVE);
    ASSERT_TRUE(bear && cub && imp);
    // Bear + Imp share no creature type: the whole move is refused, nothing changes.
    (void)castAtAll(p, QStringLiteral("Test SameType"), {bear, imp});
    EXPECT_EQ(zoneOf(bear), QString(ZoneNames::GRAVE));
    EXPECT_EQ(zoneOf(imp), QString(ZoneNames::GRAVE));
    // Two Bears share one: both go to the hand.
    ASSERT_EQ(castAtAll(p, QStringLiteral("Test SameType"), {bear, cub}), Response::RespOk);
    EXPECT_EQ(zoneOf(bear), QString(ZoneNames::HAND));
    EXPECT_EQ(zoneOf(cub), QString(ZoneNames::HAND));
}

TEST_F(T6TgtConstraintsBTest, TargetsWithDifferentNames)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bear = put(p, QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    Server_Card *bear2 = put(p, QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    Server_Card *zombie = put(p, QStringLiteral("Test Zombie"), ZoneNames::GRAVE);
    ASSERT_TRUE(bear && bear2 && zombie);
    // Two cards with the same name: refused.
    (void)castAtAll(p, QStringLiteral("Test DiffNames"), {bear, bear2});
    EXPECT_EQ(zoneOf(bear), QString(ZoneNames::GRAVE));
    EXPECT_EQ(zoneOf(bear2), QString(ZoneNames::GRAVE));
    // Different names: both go to the hand.
    ASSERT_EQ(castAtAll(p, QStringLiteral("Test DiffNames"), {bear, zombie}), Response::RespOk);
    EXPECT_EQ(zoneOf(bear), QString(ZoneNames::HAND));
    EXPECT_EQ(zoneOf(zombie), QString(ZoneNames::HAND));
}

// A changeling is every creature type, but it must not make two disjointly typed creatures share one: with
// {changeling, Wizard, Goblin} the Wizard and the Goblin still share nothing.
TEST_F(T6TgtConstraintsBTest, ChangelingDoesNotJoinDisjointTargets)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *shifter = put(p, QStringLiteral("Test Shifter"), ZoneNames::GRAVE);
    Server_Card *wizard = put(p, QStringLiteral("Test Wizard"), ZoneNames::GRAVE);
    Server_Card *goblin = put(p, QStringLiteral("Test Goblin"), ZoneNames::GRAVE);
    ASSERT_TRUE(shifter && wizard && goblin);
    // Wizard and Goblin share no creature type, and the changeling can't join them: the resolve is refused.
    (void)castAtAll(p, QStringLiteral("Test SameTypeCounter"), {shifter, wizard, goblin});
    for (Server_Card *each : {shifter, wizard, goblin}) {
        EXPECT_EQ(each->getCounters().value(each->counterIdForType(QStringLiteral("P1P1")), 0), 0);
    }
}

// The changeling itself shares a type with any creature, so a pair with one is accepted.
TEST_F(T6TgtConstraintsBTest, ChangelingSharesWithAnyCreature)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *shifter = put(p, QStringLiteral("Test Shifter"), ZoneNames::GRAVE);
    Server_Card *wizard = put(p, QStringLiteral("Test Wizard"), ZoneNames::GRAVE);
    ASSERT_TRUE(shifter && wizard);
    ASSERT_EQ(castAtAll(p, QStringLiteral("Test SameTypeCounter"), {shifter, wizard}), Response::RespOk);
    for (Server_Card *each : {shifter, wizard}) {
        EXPECT_EQ(each->getCounters().value(each->counterIdForType(QStringLiteral("P1P1")), 0), 1);
    }
}

// Two plain creatures sharing nothing are refused.
TEST_F(T6TgtConstraintsBTest, DisjointCreatureTypesRefused)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *wizard = put(p, QStringLiteral("Test Wizard"), ZoneNames::GRAVE);
    Server_Card *goblin = put(p, QStringLiteral("Test Goblin"), ZoneNames::GRAVE);
    ASSERT_TRUE(wizard && goblin);
    (void)castAtAll(p, QStringLiteral("Test SameTypeCounter"), {wizard, goblin});
    for (Server_Card *each : {wizard, goblin}) {
        EXPECT_EQ(each->getCounters().value(each->counterIdForType(QStringLiteral("P1P1")), 0), 0);
    }
}
