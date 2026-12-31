/** @file t8_832_draw_effect_held_replacement_test.cpp
 *  @brief t8-832: an Effect-held Draw replacement whose body deals damage to what the Effect remembers (Words of War):
 *         the draw gate and planDrawOutcomes run the body, retire the Effect, and undo puts all of it back. The real
 *         Forge script is checked for support (skipped without FORGE_CARDSFOLDER).
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/effect_support_draw.h"
#include "game/effects/replacement_body.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_gap_recorder.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QSet>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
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
QString forgeScript(const QString &name)
{
    const QString dir = QProcessEnvironment::systemEnvironment().value(QStringLiteral("FORGE_CARDSFOLDER"));
    if (dir.isEmpty()) {
        return {};
    }
    QFile file(dir + QLatin1Char('/') + name.at(0) + QLatin1Char('/') + name + QStringLiteral(".txt"));
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
}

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

const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"cantrip", "Name:Test Cantrip\nManaCost:U\nTypes:Sorcery\nA:SP$ Draw | Defined$ You | NumCards$ 1\n"},
    // Words of War, made up under another name.
    {"war", "Name:Test War\nManaCost:R\nTypes:Enchantment\n"
            "A:AB$ Effect | Cost$ 0 | ValidTgts$ Player | RememberObjects$ Targeted | ImprintCards$ Self | "
            "ReplacementEffects$ DrawReplace\n"
            "SVar:DrawReplace:Event$ Draw | ValidPlayer$ You | ReplaceWith$ WarDamage | Description$ x\n"
            "SVar:WarDamage:DB$ DealDamage | Defined$ Remembered | DamageSource$ Imprinted | NumDmg$ 2 | "
            "SubAbility$ ExileEffect\n"
            "SVar:ExileEffect:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n"},
    // The same, but it may target any permanent.
    {"waranything", "Name:Test War Any\nManaCost:R\nTypes:Enchantment\n"
                    "A:AB$ Effect | Cost$ 0 | ValidTgts$ Any | RememberObjects$ Targeted | ImprintCards$ Self | "
                    "ReplacementEffects$ DrawReplace\n"
                    "SVar:DrawReplace:Event$ Draw | ValidPlayer$ You | ReplaceWith$ WarDamage | Description$ x\n"
                    "SVar:WarDamage:DB$ DealDamage | Defined$ Remembered | DamageSource$ Imprinted | NumDmg$ 2 | "
                    "SubAbility$ ExileEffect\n"
                    "SVar:ExileEffect:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n"},
    {"ogre", "Name:Test Ogre\nManaCost:3 G\nTypes:Creature Ogre\nPT:3/3\n"},
    {"walker", "Name:Test Walker\nManaCost:3 U\nTypes:Planeswalker Test\nLoyalty:4\n"},
    // A creature only while its controller has no artifact.
    {"waning", "Name:Test Waning\nManaCost:2\nTypes:Creature Spirit\nPT:2/2\n"
               "S:Mode$ Continuous | Affected$ Card.Self | RemoveType$ Creature | IsPresent$ Artifact.YouCtrl\n"},
    {"idol", "Name:Test Idol\nManaCost:1\nTypes:Artifact\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test War", "Test War Any", "Test Cantrip", "Test Ogre", "Test Walker", "Test Waning", "Test Idol"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class WarDrawTest : public ::testing::Test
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

    static int size(Server_Player *player, const char *name)
    {
        return static_cast<int>(zone(player, name)->getCards().size());
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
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

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    /// The Effect held by @p player that carries replacement lines.
    int heldDrawReplacements(Server_Player *player) const
    {
        int held = 0;
        for (const auto &effect : game->getEffectStatics()) {
            if (effect.controllerId == player->getPlayerId() && !effect.replacements.isEmpty()) {
                ++held;
            }
        }
        return held;
    }

    static Event_PromptRequest promptOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext) &&
                !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
                return event.GetExtension(Event_PromptRequest::ext);
            }
        }
        return {};
    }

    static Response::ResponseCode answer(Server_Player *player, const Event_PromptRequest &request, unsigned option)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(request.prompt().prompt_id());
        cmd.add_option(option);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    /// The gap records written so far, as `code: detail`, for a failing expectation.
    QStringList gaps() const
    {
        QStringList out;
        for (const gaplog::GapRecord &gap : game->gapRecorder().snapshot().gaps) {
            out << gap.code + QStringLiteral(": ") + gap.detail;
        }
        return out;
    }

    static Response::ResponseCode target(Server_Player *player, const Server_Card *spell, Server_Player *victim)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(player->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(victim->getPlayerId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static Response::ResponseCode targetCard(Server_Player *player, const Server_Card *spell, const Server_Card *victim)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(player->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(players1Id);
        cmd.set_target_zone(ZoneNames::TABLE);
        cmd.set_target_card_id(victim->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    /// Activates "Test War Any" at a card of player 1's.
    void castWarAtCard(const QString &victimName)
    {
        Server_Card *victim = put(players[1], victimName, ZoneNames::TABLE);
        ASSERT_NE(victim, nullptr);
        Server_Card *war = put(players[0], "Test War Any", ZoneNames::TABLE);
        ASSERT_NE(war, nullptr);
        Command_ActivateAbility activate;
        activate.set_card_id(war->getId());
        activate.set_zone(ZoneNames::TABLE);
        activate.set_ability_index(0);
        activate.set_pay_cost(false);
        ResponseContainer rc(0);
        GameEventStorage activated;
        ASSERT_EQ(players[0]->cmdActivateAbility(activate, rc, activated), Response::RespOk);
        Server_Card *ability = zone(players[0], ZoneNames::STACK)->getCards().last();
        ASSERT_EQ(targetCard(players[0], ability, victim), Response::RespOk);
        GameEventStorage cast;
        ASSERT_EQ(resolve(players[0], ability, cast), Response::RespOk) << gaps().join(QLatin1Char('\n')).toStdString();
        victimCard = victim;
    }

    Server_Card *victimCard = nullptr;
    static constexpr int players1Id = 1;

    /// Activates the war enchantment at @p victim; the Effect holding the draw replacement is left.
    void castWar(Server_Player *victim)
    {
        Server_Card *war = put(players[0], "Test War", ZoneNames::TABLE);
        ASSERT_NE(war, nullptr);
        Command_ActivateAbility activate;
        activate.set_card_id(war->getId());
        activate.set_zone(ZoneNames::TABLE);
        activate.set_ability_index(0);
        activate.set_pay_cost(false);
        ResponseContainer rc(0);
        GameEventStorage activated;
        ASSERT_EQ(players[0]->cmdActivateAbility(activate, rc, activated), Response::RespOk);
        const QList<Server_Card *> stack = zone(players[0], ZoneNames::STACK)->getCards();
        ASSERT_FALSE(stack.isEmpty());
        Server_Card *ability = stack.last();
        ASSERT_EQ(target(players[0], ability, victim), Response::RespOk);
        GameEventStorage cast;
        ASSERT_EQ(resolve(players[0], ability, cast), Response::RespOk) << gaps().join(QLatin1Char('\n')).toStdString();
        ASSERT_EQ(heldDrawReplacements(players[0]), 1);
    }
};

TEST_F(WarDrawTest, TheNextDrawDealsDamageToTheTargetInsteadAndRetiresTheEffect)
{
    startGame();
    castWar(players[1]);
    Server_Card *cantrip = put(players[0], "Test Cantrip", ZoneNames::STACK);
    const int handBefore = size(players[0], ZoneNames::HAND);
    const int deckBefore = size(players[0], ZoneNames::DECK);
    const int lifeBefore = life(players[1]);

    GameEventStorage draw;
    ASSERT_EQ(resolve(players[0], cantrip, draw), Response::RespOk) << gaps().join(QLatin1Char('\n')).toStdString();
    EXPECT_EQ(size(players[0], ZoneNames::HAND), handBefore) << "the draw was replaced";
    EXPECT_EQ(size(players[0], ZoneNames::DECK), deckBefore);
    EXPECT_EQ(life(players[1]), lifeBefore - 2);
    EXPECT_EQ(heldDrawReplacements(players[0]), 0) << "the once-only Effect is used up";

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(life(players[1]), lifeBefore);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), handBefore);
    EXPECT_EQ(size(players[0], ZoneNames::DECK), deckBefore);
    EXPECT_EQ(heldDrawReplacements(players[0]), 1) << "undo puts the Effect back";
}

TEST_F(WarDrawTest, ACreatureTargetTakesTheDamageAndUndoClearsIt)
{
    startGame();
    castWarAtCard("Test Ogre");
    ASSERT_NE(victimCard, nullptr);
    Server_Card *cantrip = put(players[0], "Test Cantrip", ZoneNames::STACK);
    GameEventStorage draw;
    ASSERT_EQ(resolve(players[0], cantrip, draw), Response::RespOk) << gaps().join(QLatin1Char('\n')).toStdString();
    EXPECT_EQ(victimCard->getDamage(), 2);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(victimCard->getDamage(), 0);
    EXPECT_EQ(heldDrawReplacements(players[0]), 1);
}

TEST_F(WarDrawTest, APlaneswalkerTargetIsLeftToTheTable)
{
    startGame();
    castWarAtCard("Test Walker");
    ASSERT_NE(victimCard, nullptr);
    Server_Card *cantrip = put(players[0], "Test Cantrip", ZoneNames::STACK);
    GameEventStorage draw;
    resolve(players[0], cantrip, draw);
    EXPECT_EQ(victimCard->getDamage(), 0) << "a planeswalker takes no creature damage";
    EXPECT_TRUE(zone(players[1], ZoneNames::TABLE)->getCards().contains(victimCard));
    bool refused = false;
    for (const QString &gap : gaps()) {
        refused = refused || gap.contains(QStringLiteral("by hand"));
    }
    EXPECT_TRUE(refused) << "the planeswalker form is refused, not run wrongly";
}

TEST_F(WarDrawTest, ATargetThatIsNoLongerACreatureTakesNoDamage)
{
    startGame();
    castWarAtCard("Test Waning");
    ASSERT_NE(victimCard, nullptr);
    ASSERT_NE(put(players[1], "Test Idol", ZoneNames::TABLE), nullptr);
    Server_Card *cantrip = put(players[0], "Test Cantrip", ZoneNames::STACK);
    const int handBefore = size(players[0], ZoneNames::HAND);
    GameEventStorage draw;
    ASSERT_EQ(resolve(players[0], cantrip, draw), Response::RespOk) << gaps().join(QLatin1Char('\n')).toStdString();
    EXPECT_EQ(victimCard->getDamage(), 0);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), handBefore) << "the draw was still replaced";
    EXPECT_EQ(heldDrawReplacements(players[0]), 0);
}

TEST_F(WarDrawTest, PlanDrawOutcomesPlansTheEffectHeldBodyAndRetiresIt)
{
    startGame();
    castWar(players[1]);
    const auto plan =
        effectsupport::planDrawReplacement(game, server.library, players[0], 1, {}, effectsupport::DrawBodies::Allow);
    ASSERT_EQ(plan.refusedBy, nullptr);
    ASSERT_EQ(plan.outcomes.size(), 1);
    EffectPlanContext ctx;
    ctx.game = game;
    ctx.library = &server.library;
    ctx.players = {players[0], players[1], players[2]};
    int drawn = 0;
    QList<std::shared_ptr<PlannedEffect>> out;
    const QString reason = effecthandlers::planDrawOutcomes(
        ctx, players[0], plan,
        [&](Server_Player *, int amount) -> std::shared_ptr<PlannedEffect> {
            drawn += amount;
            return nullptr;
        },
        out);
    ASSERT_EQ(reason, QString()) << gaps().join(QLatin1Char('\n')).toStdString();
    EXPECT_EQ(drawn, 0) << "the replaced draw draws nothing";
    ASSERT_FALSE(out.isEmpty());
    const int lifeBefore = life(players[1]);
    GameEventStorage ges;
    QList<ResolveUndoStep> undoSteps;
    for (const auto &effect : out) {
        effect->execute(ges, undoSteps);
    }
    EXPECT_EQ(life(players[1]), lifeBefore - 2);
    EXPECT_EQ(heldDrawReplacements(players[0]), 0) << "the Effect is used up";
    EXPECT_FALSE(undoSteps.isEmpty());
}

} // namespace

TEST(T832DrawEffectHeld, WordsOfWarIsRead)
{
    const QString text = forgeScript(QStringLiteral("words_of_war"));
    if (text.isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    const rules::FaceSupport support = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
    QStringList problems = support.vetoReasons;
    for (const rules::AbilitySupport &ability : support.abilities) {
        if (!ability.supported) {
            problems.append(ability.source + QLatin1Char(' ') + ability.api + QLatin1Char(':') +
                            ability.reasons.join(QLatin1Char('|')));
        }
    }
    EXPECT_TRUE(problems.isEmpty()) << problems.join(QStringLiteral(" ; ")).toStdString();
}
