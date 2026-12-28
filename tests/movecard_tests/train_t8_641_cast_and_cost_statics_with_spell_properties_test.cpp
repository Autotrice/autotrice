/** @file t8_641_cast_and_cost_statics_with_spell_properties_test.cpp
 *  @brief T8-641: `Mode$ AlternativeCost | ValidSA$ Spell` statics on a permanent (Fist of Suns, Rooftop Storm,
 *         Runeforge Champion) are read at payment for the controller's spells the line names.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_card_support.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"swamp", "Name:Swamp\nTypes:Basic Land Swamp\n"},
    {"plains", "Name:Plains\nTypes:Basic Land Plains\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"zombie", "Name:Test Zombie\nManaCost:2 B\nTypes:Creature Zombie\nPT:2/2\n"},
    {"rune", "Name:Test Rune\nManaCost:2 U\nTypes:Enchantment Aura Rune\nK:Enchant creature\n"},
    {"evoker", "Name:Test Evoker\nManaCost:4 G\nTypes:Creature Elemental\nPT:3/3\n"
               "S:Mode$ AlternativeCost | ValidSA$ Spell.Self | EffectZone$ All | Cost$ G\n"},
    // Fist of Suns / Jodah / Leyline of Mutation: every spell its controller casts.
    {"fist",
     "Name:Test Fist\nManaCost:3\nTypes:Artifact\nS:Mode$ AlternativeCost | ValidSA$ Spell | ValidPlayer$ You | "
     "Cost$ W U B R G | Description$ You may pay {W}{U}{B}{R}{G} rather than pay the mana cost for spells that "
     "you cast.\n"},
    // Rooftop Storm: Zombie creature spells for {0}.
    {"storm",
     "Name:Test Storm\nManaCost:5 U\nTypes:Creature Zombie\nPT:1/1\nS:Mode$ AlternativeCost | ValidSA$ Spell | "
     "ValidCard$ Creature.Zombie | ValidPlayer$ You | Cost$ 0 | Description$ x\n"},
    // Runeforge Champion: Rune spells for {1}.
    {"champion",
     "Name:Test Champion\nManaCost:2 R\nTypes:Creature Dwarf\nPT:2/2\nS:Mode$ AlternativeCost | ValidSA$ Spell | "
     "ValidCard$ Card.Rune | ValidPlayer$ You | Cost$ 1 | Description$ x\n"},
    // A spell filter that a changeling can't be judged by (Token is an unsure word).
    {"tokens", "Name:Test Tokens\nManaCost:3\nTypes:Artifact\nS:Mode$ AlternativeCost | ValidSA$ Spell | "
               "ValidCard$ Creature.Token | ValidPlayer$ You | Cost$ 0\n"},
    {"shifter", "Name:Test Shifter\nManaCost:2 B\nTypes:Creature Shapeshifter\nPT:2/2\nK:Changeling\n"},
    // A granted cost the payer can't read (Dream Halls).
    {"halls", "Name:Test Halls\nManaCost:3 U U\nTypes:Enchantment\nS:Mode$ AlternativeCost | ValidSA$ Spell | "
              "ValidPlayer$ You | Cost$ Discard<1/Hand>\n"},
    // Another source zone is still read by nothing here.
    {"avatar",
     "Name:Test Avatar\nManaCost:3\nTypes:Artifact\nS:Mode$ AlternativeCost | ValidSA$ Spell | ValidPlayer$ You | "
     "Cost$ W U B R G | EffectZone$ Command\n"},
};

/// The real script of @p file ("f/fist_of_suns.txt"), or an empty string.
QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Zombie", "Test Rune", "Test Evoker", "Test Fist", "Test Storm",
                             "Test Champion", "Test Avatar", "Test Halls", "Test Shifter", "Test Tokens"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Swamp", "main");
        deck.addCard("Plains", "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

struct Paid
{
    Response::ResponseCode code = Response::RespInternalError;
    Response_PayCost response;
    bool hasResponse = false;

    [[nodiscard]] bool hasIssueContaining(const char *text) const
    {
        for (const std::string &issue : response.issues()) {
            if (QString::fromStdString(issue).contains(QLatin1String(text))) {
                return true;
            }
        }
        return false;
    }
};

struct Pay
{
    bool preview = false;
    int kicks = -1; ///< times kicked; negative sends none
    bool alt = false;
    bool buyback = false;
    int x = -1; ///< announced X; negative sends none
    bool hasPayment = false;
    int w = 0, u = 0, b = 0, r = 0, g = 0, c = 0;
    QList<int> sources;          ///< card ids to tap (ability 0)
    QList<QString> sourceChoice; ///< one choice per source, empty for none
};

class T8641Test : public ::testing::Test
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

    void startGame(bool commander = false, bool automate = true)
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
                          .commanderRules = commander,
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
        game->setActivePhase(3); // FLASH-TIMING: first main phase, so sorcery-speed casts are allowed
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to @p to and returns it.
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

    /// Moves the card with id @p id from @p player's hand or library to @p to and returns it.
    static Server_Card *putById(Server_Player *player, int id, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getId() != id) {
                    continue;
                }
                CardToMove move;
                // A hidden zone (the library) names the position; every other zone the card id.
                move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : id);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                return zone(player, to)->getCard(id);
            }
        }
        return nullptr;
    }

    static void move(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        CardToMove cardToMove;
        cardToMove.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, zone(player, from), {&cardToMove}, zone(player, to), 0, 0), Response::RespOk);
    }

    /// Puts @p name in @p player's graveyard and casts it from there; returns the spell on the stack.
    Server_Card *castFromGrave(Server_Player *player, const QString &name)
    {
        Server_Card *card = put(player, name, ZoneNames::GRAVE);
        if (!card) {
            return nullptr;
        }
        move(player, card, ZoneNames::GRAVE, ZoneNames::STACK);
        return zone(player, ZoneNames::STACK)->getCard(card->getId());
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

    static Server_Counter *counter(Server_Player *player, const QString &name)
    {
        for (Server_Counter *c : player->getCounters()) {
            if (c->getName() == name) {
                return c;
            }
        }
        return nullptr;
    }

    static int pool(Server_Player *player, const QString &name)
    {
        const Server_Counter *c = counter(player, name);
        return c ? c->getCount() : -1;
    }

    static void setPool(Server_Player *player, const QString &name, int value)
    {
        Server_Counter *c = counter(player, name);
        ASSERT_NE(c, nullptr);
        ASSERT_TRUE(c->setCount(value) || c->getCount() == value);
    }

    static Paid pay(Server_Player *player, const Server_Card *spell, GameEventStorage &ges, const Pay &p = {})
    {
        Command_PayCost cmd;
        cmd.set_card_id(spell ? spell->getId() : 12345);
        cmd.set_preview(p.preview);
        if (p.kicks >= 0) {
            cmd.set_kicks(p.kicks);
        }
        if (p.x >= 0) {
            cmd.set_x(p.x);
        }
        if (p.buyback) {
            cmd.set_buyback(true);
        }
        if (p.alt) {
            cmd.set_alt_cost(true);
        }
        if (p.hasPayment) {
            auto *m = cmd.mutable_payment();
            m->set_w(p.w);
            m->set_u(p.u);
            m->set_b(p.b);
            m->set_r(p.r);
            m->set_g(p.g);
            m->set_c(p.c);
        }
        for (int i = 0; i < p.sources.size(); ++i) {
            auto *source = cmd.add_sources();
            source->set_card_id(p.sources[i]);
            if (!p.sourceChoice.value(i).isEmpty()) {
                source->add_choice(p.sourceChoice[i].toStdString());
            }
        }
        ResponseContainer rc(0);
        Paid result;
        result.code = player->cmdPayCost(cmd, rc, ges);
        if (auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension())) {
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

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    /// Resolves @p card through the game-command pipeline (what a client's command takes), so the enters
    /// processing that follows a resolve runs.
    static Response::ResponseCode resolveCommand(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ResolveCard::ext);
        cmd->set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->processGameCommand(command, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    /// Moves every card called @p name out of the hand of @p player into the library.
    static void emptyHandOf(Server_Player *player, const QString &name)
    {
        for (Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
            if (card->getName() == name) {
                move(player, card, ZoneNames::HAND, ZoneNames::DECK);
            }
        }
    }

    /// Answers the open prompt with option @p index, or cancels it when negative.
    void answer(Server_Player *player, int index)
    {
        const PendingResolve *prompt = game->getPendingResolve();
        ASSERT_NE(prompt, nullptr);
        Command_PromptResponse cmd;
        cmd.set_prompt_id(prompt->promptId);
        if (index < 0) {
            cmd.set_cancel(true);
        } else {
            cmd.add_option(index);
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdPromptResponse(cmd, rc, ges), Response::RespOk);
    }

    /// The first game-log notice's type and reason a command left in @p ges ("type: reason").
    static QString refusalNotice(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                const Event_GameLogNotice &notice = event.GetExtension(Event_GameLogNotice::ext);
                return QStringLiteral("%1: %2").arg(notice.notice_type()).arg(QString::fromStdString(notice.reason()));
            }
        }
        return {};
    }

    static int handSize(Server_Player *player)
    {
        return zone(player, ZoneNames::HAND)->getCards().size();
    }

    static Response::ResponseCode
    confirm(Server_Player *player, Command_ConfirmCombat::Step step, GameEventStorage &ges)
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(step);
        cmd.set_force(true);
        ResponseContainer rc(0);
        return player->cmdConfirmCombat(cmd, rc, ges);
    }

    /// Player 0 declares @p attacker against player 1 (it is the declare attackers step).
    void declareAttacker(Server_Card *attacker)
    {
        Command_DeclareAttacker decl;
        decl.set_card_id(attacker->getId());
        decl.set_defender_player_id(1);
        decl.set_defender_card_id(-1);
        decl.set_force(true);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdDeclareAttacker(decl, rc, ges), Response::RespOk);
    }

    /// The attackers are confirmed and the game is in the declare blockers step.
    void confirmAttackers()
    {
        GameEventStorage ges;
        ASSERT_EQ(confirm(players[0], Command_ConfirmCombat::ATTACKERS, ges), Response::RespOk);
        game->setActivePhase(6);
    }

    void declareBlocker(Server_Card *blocker, Server_Card *attacker)
    {
        Command_DeclareBlocker block;
        block.set_card_id(blocker->getId());
        block.set_attacker_player_id(0);
        block.set_attacker_card_id(attacker->getId());
        block.set_force(true);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[1]->cmdDeclareBlocker(block, rc, ges), Response::RespOk);
    }

    void confirmBlockers()
    {
        GameEventStorage ges;
        ASSERT_EQ(confirm(players[1], Command_ConfirmCombat::BLOCKERS, ges), Response::RespOk);
    }

    /// Player 0 attacks player 1 with @p attacker; @p blocker (player 1's) blocks it when given; blocks confirmed.
    void attack(Server_Card *attacker, Server_Card *blocker = nullptr)
    {
        game->setActivePhase(5);
        declareAttacker(attacker);
        confirmAttackers();
        if (blocker) {
            declareBlocker(blocker, attacker);
        }
        confirmBlockers();
    }
};

/// Casts @p name onto the stack and returns the spell.
#define CAST(spell, name, p)                                                                                           \
    Server_Card *spell = put(p, name, ZoneNames::STACK);                                                               \
    ASSERT_NE(spell, nullptr)

namespace
{
constexpr const char *kStatic = "static:AlternativeCost:other-spells";
}

TEST_F(T8641Test, BattlefieldSourceCostsForOtherSpellsAreNoLongerVetoed)
{
    startGame();
    for (const char *name : {"Test Fist", "Test Storm", "Test Champion"}) {
        const rules::CardScriptLibrary::Lookup found = server.library.find(QString::fromLatin1(name));
        ASSERT_NE(found.script, nullptr) << name;
        EXPECT_FALSE(
            rules::checkSupport(found.script->faces.first()).vetoReasons.contains(QString::fromLatin1(kStatic)))
            << name;
    }
    // The command-zone source is not read, so it stays manual.
    const rules::CardScriptLibrary::Lookup avatar = server.library.find(QStringLiteral("Test Avatar"));
    ASSERT_NE(avatar.script, nullptr);
    EXPECT_TRUE(rules::checkSupport(avatar.script->faces.first()).vetoReasons.contains(QString::fromLatin1(kStatic)));
}

TEST_F(T8641Test, RealCardsLeaveTheVetoList)
{
    startGame();
    for (const char *file : {"f/fist_of_suns.txt", "j/jodah_archmage_eternal.txt", "l/leyline_of_mutation.txt",
                             "r/rooftop_storm.txt", "r/runeforge_champion.txt"}) {
        const QString text = realScript(QString::fromLatin1(file));
        if (text.isEmpty()) {
            GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
        }
        const rules::CardScript script = rules::CardScript::parse(text);
        EXPECT_FALSE(rules::checkSupport(script.faces.first()).vetoReasons.contains(QString::fromLatin1(kStatic)))
            << file;
    }
}

TEST_F(T8641Test, AnyOfYourSpellsMayBePaidForTheGrantedCostWhileTheSourceIsOut)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bear = put(p, "Test Bear", ZoneNames::STACK);
    GameEventStorage noSource;
    EXPECT_NE(pay(p, bear, noSource, {.alt = true}).code, Response::RespOk) << "no source: no alternative cost";
    put(p, "Test Fist");
    GameEventStorage preview;
    const Paid priced = pay(p, bear, preview, {.preview = true, .alt = true});
    ASSERT_EQ(priced.code, Response::RespOk);
    EXPECT_EQ(priced.response.cost(), "W U B R G");
    EXPECT_TRUE(priced.response.alt_cost_paid());
    setPool(p, "w", 1);
    setPool(p, "u", 1);
    setPool(p, "b", 1);
    setPool(p, "r", 1);
    setPool(p, "g", 1);
    GameEventStorage ges;
    const Paid paid = pay(p, bear, ges, {.alt = true});
    EXPECT_EQ(paid.code, Response::RespOk) << refusalNotice(ges).toStdString();
    EXPECT_TRUE(paid.response.alt_cost_paid());
    EXPECT_EQ(pool(p, "w") + pool(p, "u") + pool(p, "b") + pool(p, "r") + pool(p, "g"), 0);
    EXPECT_EQ(undoMana(p, ges), Response::RespOk) << "one unit";
    EXPECT_EQ(pool(p, "w") + pool(p, "g"), 2);
}

TEST_F(T8641Test, TheOpponentsSourceDoesNotHelpYou)
{
    startGame();
    put(players[1], "Test Fist");
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::STACK);
    GameEventStorage ges;
    EXPECT_NE(pay(players[0], bear, ges, {.alt = true}).code, Response::RespOk);
}

TEST_F(T8641Test, SpellFilterOnTheSourceLimitsWhichSpellsGetTheCost)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Storm");
    Server_Card *zombie = put(p, "Test Zombie", ZoneNames::STACK);
    GameEventStorage ges;
    EXPECT_EQ(pay(p, zombie, ges, {.alt = true}).code, Response::RespOk) << refusalNotice(ges).toStdString();
    Server_Card *bear = put(p, "Test Bear", ZoneNames::STACK);
    GameEventStorage ges2;
    EXPECT_NE(pay(p, bear, ges2, {.alt = true}).code, Response::RespOk) << "not a Zombie";
}

TEST_F(T8641Test, RuneSpellsPayOneGeneric)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Champion");
    Server_Card *rune = put(p, "Test Rune", ZoneNames::STACK);
    GameEventStorage preview;
    const Paid priced = pay(p, rune, preview, {.preview = true, .alt = true});
    ASSERT_EQ(priced.code, Response::RespOk);
    EXPECT_EQ(priced.response.cost(), "1");
}

TEST_F(T8641Test, ACostGrantedBesideTheSpellsOwnStaysByHand)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Fist");
    Server_Card *evoker = put(p, "Test Evoker", ZoneNames::STACK);
    GameEventStorage ges;
    const Paid paid = pay(p, evoker, ges, {.alt = true});
    EXPECT_NE(paid.code, Response::RespOk);
    EXPECT_TRUE(paid.hasIssueContaining("pay it by hand"));
}

TEST_F(T8641Test, SeveralGrantedCostsStayByHand)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Fist");
    put(p, "Test Storm");
    Server_Card *zombie = put(p, "Test Zombie", ZoneNames::STACK);
    GameEventStorage ges;
    const Paid paid = pay(p, zombie, ges, {.alt = true});
    EXPECT_NE(paid.code, Response::RespOk);
    EXPECT_TRUE(paid.hasIssueContaining("pay it by hand"));
}

TEST_F(T8641Test, AGrantedCostThatCannotBeReadStaysByHand)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Fist");
    put(p, "Test Halls");
    Server_Card *bear = put(p, "Test Bear", ZoneNames::STACK);
    GameEventStorage ges;
    const Paid paid = pay(p, bear, ges, {.alt = true});
    EXPECT_NE(paid.code, Response::RespOk);
    EXPECT_TRUE(paid.hasIssueContaining("pay it by hand"));
}

TEST_F(T8641Test, ASpellTheFilterCannotJudgeIsNotGrantedTheCost)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Tokens");
    Server_Card *spell = put(p, "Test Shifter", ZoneNames::STACK);
    GameEventStorage ges;
    EXPECT_NE(pay(p, spell, ges, {.alt = true}).code, Response::RespOk);
}

} // namespace
