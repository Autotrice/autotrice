#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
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
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_game_say.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <memory>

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

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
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
    {"ogre",
     "Name:Test Ogre\nManaCost:3 R R\nTypes:Creature Ogre\nPT:4/4\n"
     "K:CARDNAME can't be destroyed by lethal damage unless lethal damage dealt by a single source is marked on "
     "it.\n"},
    {"sweep2",
     "Name:Test Sweep Two\nManaCost:2 R\nTypes:Sorcery\nA:SP$ DamageAll | ValidCards$ Creature | NumDmg$ 2\n"},
    {"sweep4",
     "Name:Test Sweep Four\nManaCost:2 R\nTypes:Sorcery\nA:SP$ DamageAll | ValidCards$ Creature | NumDmg$ 4\n"},
    {"branch", "Name:Test Branch Sweep\nManaCost:2 R\nTypes:Sorcery\nA:SP$ Branch | BranchConditionSVar$ X | "
               "BranchConditionSVarCompare$ GE1 | TrueSubAbility$ DBBig | FalseSubAbility$ DBSmall\n"
               "SVar:X:Count$Valid Creature.YouCtrl\n"
               "SVar:DBBig:DB$ DamageAll | ValidCards$ Creature | NumDmg$ 4\n"
               "SVar:DBSmall:DB$ DamageAll | ValidCards$ Creature | NumDmg$ 2\n"},
    {"pumpsweep", "Name:Test Pump Sweep\nManaCost:2 R\nTypes:Sorcery\nA:SP$ PutCounterAll | ValidCards$ Creature | "
                  "CounterType$ P1P1 | CounterNum$ 1 | SubAbility$ DBHit\n"
                  "SVar:DBHit:DB$ DamageAll | ValidCards$ Creature | NumDmg$ 4\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Ogre", "Test Sweep Two", "Test Sweep Two", "Test Sweep Four", "Test Branch Sweep", "Test Pump Sweep"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class LethalTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    ResponseContainer rc{0};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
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

    Response::ResponseCode send(Server_Player *player, const GameCommand &command, GameEventStorage &ges)
    {
        return player->processGameCommand(command, rc, ges);
    }

    /// Moves a card between zones with a client's Command_MoveCard, so the server recomputes afterwards.
    Server_Card *move(Server_Player *player, Server_Card *card, const char *toZone)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(card->getZone()->getName().toStdString());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(toZone);
        cmd->set_x(0);
        cmd->set_y(0);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        const QList<Server_Card *> before = zone(player, toZone)->getCards();
        GameEventStorage ges;
        EXPECT_EQ(send(player, command, ges), Response::RespOk);
        for (Server_Card *moved : zone(player, toZone)->getCards()) {
            if (!before.contains(moved)) {
                return moved;
            }
        }
        return nullptr;
    }

    /// Takes the first card called @p name from hand or library to @p to.
    Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        Server_Card *inHand = nullptr;
        for (Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
            if (card->getName() == name) {
                inHand = card;
                break;
            }
        }
        if (!inHand) {
            const QList<Server_Card *> deck = zone(player, ZoneNames::DECK)->getCards();
            for (int i = 0; i < deck.size() && !inHand; ++i) {
                if (deck[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, ZoneNames::HAND)->getCards();
                    CardToMove cardMove;
                    cardMove.set_card_id(i);
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::DECK), {&cardMove},
                                               zone(player, ZoneNames::HAND), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, ZoneNames::HAND)->getCards()) {
                        if (!before.contains(moved)) {
                            inHand = moved;
                        }
                    }
                }
            }
        }
        if (!inHand) {
            ADD_FAILURE() << "no " << name.toStdString();
            return nullptr;
        }
        return move(player, inHand, to);
    }

    /// Casts @p spell for @p caster: onto the stack, an arrow to @p target (if any), then Command_ResolveCard.
    Response::ResponseCode cast(Server_Player *caster,
                                const QString &spell,
                                Server_Card *target,
                                GameEventStorage &ges,
                                Server_Card **spellOut = nullptr)
    {
        Server_Card *onStack = put(caster, spell, ZoneNames::STACK);
        if (spellOut) {
            *spellOut = onStack;
        }
        if (!onStack) {
            return Response::RespInternalError;
        }
        if (target) {
            Command_CreateArrow arrowCmd;
            arrowCmd.set_start_player_id(caster->getPlayerId());
            arrowCmd.set_start_zone(ZoneNames::STACK);
            arrowCmd.set_start_card_id(onStack->getId());
            arrowCmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
            arrowCmd.set_target_zone(ZoneNames::TABLE);
            arrowCmd.set_target_card_id(target->getId());
            GameEventStorage arrowGes;
            EXPECT_EQ(caster->cmdCreateArrow(arrowCmd, rc, arrowGes), Response::RespOk);
        }
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(onStack->getId());
        return send(caster, command, ges);
    }

    Response::ResponseCode undo(Server_Player *player, GameEventStorage &ges)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(player, command, ges);
    }

    static bool resolved(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::CARD_RESOLVED) {
                return true;
            }
        }
        return false;
    }

    static QStringList reasonsFor(const char *script)
    {
        rules::CardScriptLibrary library;
        library.addScript("x", script);
        const auto lookup = library.find(QStringLiteral("Test Spell"));
        QStringList reasons;
        if (!lookup) {
            return {QStringLiteral("no script")};
        }
        const rules::FaceSupport support = rules::checkSupport(lookup.script->faces[lookup.face]);
        reasons = support.vetoReasons;
        for (const rules::AbilitySupport &a : support.abilities) {
            reasons += a.reasons;
        }
        return reasons;
    }

    static QString pt(const Server_Card *card)
    {
        return card->getPT();
    }

    void setDamage(Server_Player *player, Server_Card *card, int value)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetCardAttr::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_attribute(AttrDamage);
        cmd->set_attr_value(std::to_string(value));
        GameEventStorage ges;
        ASSERT_EQ(send(player, command, ges), Response::RespOk);
    }

    void counter(Server_Player *player, Server_Card *card, const char *type, int value, GameEventStorage &ges)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetCardCounter::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_counter_type(type);
        cmd->set_counter_value(value);
        ASSERT_EQ(send(player, command, ges), Response::RespOk);
    }

    int countNamed(Server_Player *player, const char *zoneName, const QString &name)
    {
        int count = 0;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            count += card->getName() == name ? 1 : 0;
        }
        return count;
    }

    /// Notices of @p type in the events of @p ges.
    static int noticeCount(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
    {
        int count = 0;
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            count += event.HasExtension(Event_GameLogNotice::ext) &&
                             event.GetExtension(Event_GameLogNotice::ext).notice_type() == type
                         ? 1
                         : 0;
        }
        return count;
    }
};

} // namespace

TEST_F(LethalTest, DamageBelowToughnessFromOneSourceLeavesIt)
{
    startGame();
    put(players[1], "Test Ogre", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(cast(players[0], "Test Sweep Two", nullptr, ges), Response::RespOk);
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Ogre"), 1);
}

TEST_F(LethalTest, LethalDamageFromOneSourceDestroysIt)
{
    startGame();
    put(players[1], "Test Ogre", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(cast(players[0], "Test Sweep Four", nullptr, ges), Response::RespOk);
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Ogre"), 0);
    EXPECT_EQ(countNamed(players[1], ZoneNames::GRAVE, "Test Ogre"), 1);
    // Undo puts it back with its damage as it was.
    GameEventStorage undoGes;
    ASSERT_EQ(undo(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Ogre"), 1);
}

TEST_F(LethalTest, TwoSourcesAddingUpToLethalLeaveItAndAreFlagged)
{
    startGame();
    Server_Card *ogre = put(players[1], "Test Ogre", ZoneNames::TABLE);
    ASSERT_NE(ogre, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(cast(players[0], "Test Sweep Two", nullptr, ges), Response::RespOk);
    GameEventStorage second;
    ASSERT_EQ(cast(players[0], "Test Sweep Two", nullptr, second), Response::RespOk);
    // 4 damage in total, and the server doesn't know whether the first 2 were from the same source: it doesn't destroy
    // the creature, and tells the players.
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Ogre"), 1);
    EXPECT_EQ(noticeCount(second, Event_GameLogNotice::LETHAL_DAMAGE), 1);
}

TEST_F(LethalTest, PriorDamageDoesNotStopANewSingleLethalSource)
{
    startGame();
    put(players[1], "Test Ogre", ZoneNames::TABLE);
    GameEventStorage first;
    ASSERT_EQ(cast(players[0], "Test Sweep Two", nullptr, first), Response::RespOk);
    ASSERT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Ogre"), 1);
    GameEventStorage second;
    ASSERT_EQ(cast(players[0], "Test Sweep Four", nullptr, second), Response::RespOk);
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Ogre"), 0);
    EXPECT_EQ(noticeCount(second, Event_GameLogNotice::LETHAL_DAMAGE), 0);
    GameEventStorage undoGes;
    ASSERT_EQ(undo(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Ogre"), 1);
}

TEST_F(LethalTest, UnchosenBranchArmDoesNotCountAsASource)
{
    startGame();
    put(players[1], "Test Ogre", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(cast(players[0], "Test Branch Sweep", nullptr, ges), Response::RespOk);
    // The chosen (false) arm deals only 2; the unchosen 4-damage arm must not leak in.
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Ogre"), 1);
}

TEST_F(LethalTest, DamageOfUnknownSourceThatAlreadyReachedToughnessIsLeftToPlayers)
{
    startGame();
    Server_Card *ogre = put(players[1], "Test Ogre", ZoneNames::TABLE);
    ASSERT_NE(ogre, nullptr);
    setDamage(players[1], ogre, 4);
    ASSERT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Ogre"), 1);
    GameEventStorage ges;
    ASSERT_EQ(cast(players[0], "Test Sweep Two", nullptr, ges), Response::RespOk);
    // The 4 already on it may have come from one source (it could have been indestructible): flagged, not decided.
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Ogre"), 1);
    EXPECT_EQ(noticeCount(ges, Event_GameLogNotice::LETHAL_DAMAGE), 1);
}

TEST_F(LethalTest, LethalVerdictDecidesTheOgreCaseAndCountsPlannedToughness)
{
    startGame();
    Server_Card *ogre = put(players[1], "Test Ogre", ZoneNames::TABLE);
    ASSERT_NE(ogre, nullptr);
    using creaturedamage::LethalVerdict;
    const rules::CardScriptLibrary &lib = server.library;
    // 2 + 2 new from two sources, nothing earlier: no single source of 4.
    EXPECT_EQ(creaturedamage::lethalVerdict(lib, ogre, 4, 4, 2, false, 0), LethalVerdict::SingleSourceShort);
    // 1 earlier + 2 + 2 new: even with the earlier damage no source reached 4.
    EXPECT_EQ(creaturedamage::lethalVerdict(lib, ogre, 5, 4, 2, false, 1), LethalVerdict::SingleSourceShort);
    // 2 earlier + 2 new may be one source (double strike).
    EXPECT_EQ(creaturedamage::lethalVerdict(lib, ogre, 4, 4, 2, false, 2), LethalVerdict::SourceUnknown);
    EXPECT_EQ(creaturedamage::lethalVerdict(lib, ogre, 6, 4, 2, false, 4), LethalVerdict::SourceUnknown);
    EXPECT_EQ(creaturedamage::lethalVerdict(lib, ogre, 6, 4, 4, false, 2), LethalVerdict::Lethal);
    EXPECT_EQ(creaturedamage::lethalVerdict(lib, ogre, 1, 4, 1, true, 0), LethalVerdict::Lethal);
    // Planned toughness: +1 from a planned counter saves 4 damage on a 4/4; a counter taken off makes 3 lethal.
    creaturedamage::PlannedToughness planned;
    planned.ptDelta = [](const Server_Card *, int &power, int &toughness, bool) {
        power += 1;
        toughness += 1;
    };
    int effective = 0;
    EXPECT_EQ(creaturedamage::lethalVerdict(lib, ogre, 4, 4, 4, false, 0, &planned, &effective),
              LethalVerdict::Survives);
    EXPECT_EQ(effective, 5);
    planned.counterLoss = 2;
    EXPECT_EQ(creaturedamage::lethalVerdict(lib, ogre, 3, 4, 2, false, 0, &planned, &effective),
              LethalVerdict::SingleSourceShort);
    EXPECT_EQ(effective, 3);
}

TEST_F(LethalTest, LethalLeftIsThePlainAmountAndTheSingleSourceRuleIsSeparate)
{
    startGame();
    Server_Card *ogre = put(players[1], "Test Ogre", ZoneNames::TABLE);
    ASSERT_NE(ogre, nullptr);
    const rules::CardScriptLibrary &lib = server.library;
    EXPECT_TRUE(creaturedamage::needsSingleSourceLethal(lib, ogre));
    // CR 120.6: toughness minus the damage already marked; Ogre Enforcer doesn't change that amount.
    auto left = creaturedamage::lethalLeft(lib, ogre, false, 2);
    EXPECT_EQ(left.status, creaturedamage::LethalLeftStatus::Known);
    EXPECT_EQ(left.left, 2);
    left = creaturedamage::lethalLeft(lib, ogre, false, 4);
    EXPECT_EQ(left.status, creaturedamage::LethalLeftStatus::Known);
    EXPECT_EQ(left.left, 0);
    left = creaturedamage::lethalLeft(lib, ogre, true, 2);
    EXPECT_EQ(left.left, 1);
}

TEST_F(LethalTest, UnreadPreventionExtraStyleCheckCountsEarlierDamageOfUnknownSource)
{
    startGame();
    Server_Card *ogre = put(players[1], "Test Ogre", ZoneNames::TABLE);
    ASSERT_NE(ogre, nullptr);
    using creaturedamage::LethalVerdict;
    // 3 marked earlier + 2 new on a 4/4 may be one source, so the "counters would save it" check (which takes Lethal
    // and SourceUnknown) leaves it to the players.
    EXPECT_EQ(creaturedamage::lethalVerdict(server.library, ogre, 5, 4, 2, false, 3), LethalVerdict::SourceUnknown);
}

TEST_F(LethalTest, PlannedCounterOnAnOgreSavesItFromFourDamage)
{
    startGame();
    put(players[1], "Test Ogre", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(cast(players[0], "Test Pump Sweep", nullptr, ges), Response::RespOk);
    // The planned +1/+1 counter makes it 5/5 when 4 lands: it survives and no notice is needed.
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Ogre"), 1);
    EXPECT_EQ(noticeCount(ges, Event_GameLogNotice::LETHAL_DAMAGE), 0);
}

TEST_F(LethalTest, StateBasedPassKeepsTwoSourcesOfTwoButOneSourceOfFourDestroys)
{
    startGame();
    Server_Card *ogre = put(players[1], "Test Ogre", ZoneNames::TABLE);
    ASSERT_NE(ogre, nullptr);
    GameEventStorage first;
    ASSERT_EQ(cast(players[0], "Test Sweep Two", nullptr, first), Response::RespOk);
    GameEventStorage second;
    ASSERT_EQ(cast(players[0], "Test Sweep Two", nullptr, second), Response::RespOk);
    // The state-based pass after the second cast: 2 + 2 from two sources is not lethal (CR 120.6, 704.5g).
    EXPECT_EQ(ogre->getDamage(), 4);
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Ogre"), 1);
    EXPECT_EQ(countNamed(players[1], ZoneNames::GRAVE, "Test Ogre"), 0);
    // A single source of 4 destroys it.
    GameEventStorage third;
    ASSERT_EQ(cast(players[0], "Test Sweep Four", nullptr, third), Response::RespOk);
    EXPECT_EQ(countNamed(players[1], ZoneNames::GRAVE, "Test Ogre"), 1);
}

TEST_F(LethalTest, ToughnessDroppingToMarkedDamageIsToldToThePlayersOnce)
{
    startGame();
    Server_Card *ogre = put(players[1], "Test Ogre", ZoneNames::TABLE);
    ASSERT_NE(ogre, nullptr);
    GameEventStorage hit;
    ASSERT_EQ(cast(players[0], "Test Sweep Two", nullptr, hit), Response::RespOk);
    ASSERT_EQ(noticeCount(hit, Event_GameLogNotice::LETHAL_DAMAGE), 0);
    // Two -1/-1 counters make it 2/2 with 2 damage. One source may have marked it, but the server doesn't keep that:
    // the creature stays and the players are told.
    GameEventStorage drop;
    counter(players[1], ogre, "-1/-1", 2, drop);
    ASSERT_EQ(ogre->getPT(), QStringLiteral("2/2"));
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Ogre"), 1);
    EXPECT_EQ(noticeCount(drop, Event_GameLogNotice::LETHAL_DAMAGE), 1);
    // The next command doesn't say it again.
    GameEventStorage next;
    counter(players[1], ogre, "charge", 1, next);
    EXPECT_EQ(noticeCount(next, Event_GameLogNotice::LETHAL_DAMAGE), 0);
}
