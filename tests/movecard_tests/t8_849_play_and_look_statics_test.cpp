// t8-849 play-and-look statics: a MayPlay permission may name the Mutate cast mode (`ValidSA$ Spell.Mutate`), which
// the server prices as the card's `K:Mutate` alternative cost. Scripts are the card's own lines.

#include "game/game_config.h"
#include "game/server_abstract_player.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_play_permissions.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
#include "game/server_rules_capabilities.h"
#include "game/server_rules_support.h"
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
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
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
#include <libcockatrice/protocol/pb/serverinfo_arrow.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/alt_cast_spec.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/play_permission_static.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/spell_ability_selector.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

using namespace rules;

namespace
{
const char *kMutatePermission = "Mode$ Continuous | Affected$ Card.Self | MayPlay$ True | ValidSA$ Spell.Mutate | "
                                "AffectedZone$ Graveyard | EffectZone$ Graveyard";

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
    {"host", "Name:Test Host\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\nK:Flying\n"},
    {"brokkos",
     "Name:Test Brokkos\nManaCost:3 G\nTypes:Legendary Creature Beast\nPT:6/6\nK:Mutate:2 G\n"
     "S:Mode$ Continuous | Affected$ Card.Self | MayPlay$ True | ValidSA$ Spell.Mutate | AffectedZone$ Graveyard | "
     "EffectZone$ Graveyard\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Host", "Test Brokkos"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 40; ++i) {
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
    bool hasPayment = false;
    int w = 0, u = 0, b = 0, r = 0, g = 0, c = 0;
    QList<int> sources;          ///< card ids to tap (ability 0)
    QList<QString> sourceChoice; ///< one choice per source, empty for none
};

class T8849PlayAndLookTest : public ::testing::Test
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

    static void move(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        CardToMove cardToMove;
        cardToMove.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, zone(player, from), {&cardToMove}, zone(player, to), 0, 0), Response::RespOk);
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

    static int handSize(Server_Player *player)
    {
        return zone(player, ZoneNames::HAND)->getCards().size();
    }
};

/// Brokkos in the graveyard, then moved to the stack the way a cast from there does.
#define CAST_FROM_GRAVE(spell, p)                                                                                      \
    Server_Card *spell = put(p, "Test Brokkos", ZoneNames::GRAVE);                                                     \
    ASSERT_NE(spell, nullptr);                                                                                         \
    ASSERT_FALSE(serverrules::playPermissionsOf(game, server.library, p->getPlayerId()).isEmpty());                    \
    move(p, spell, ZoneNames::GRAVE, ZoneNames::STACK);                                                                \
    spell = zone(p, ZoneNames::STACK)->getCards().last()

TEST_F(T8849PlayAndLookTest, TheGraveyardPermissionOffersOnlyTheMutateCast)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Host");
    CAST_FROM_GRAVE(spell, p);
    EXPECT_EQ(game->getPlayBook().castModeOf(p->getPlayerId(), spell), QStringLiteral("Mutate"));
}

TEST_F(T8849PlayAndLookTest, TheNormalCostIsRefusedFromTheGraveyardAndNothingIsSpent)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Host");
    CAST_FROM_GRAVE(spell, p);
    setPool(p, "g", 6);
    GameEventStorage ges;
    const Paid paid = pay(p, spell, ges, Pay{});
    EXPECT_FALSE(paid.response.paid());
    EXPECT_FALSE(spell->isMutateCast());
    EXPECT_EQ(pool(p, "g"), 6);
}

TEST_F(T8849PlayAndLookTest, TheMutateCostIsChargedAndUndoGivesItBack)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Host");
    CAST_FROM_GRAVE(spell, p);
    setPool(p, "g", 6);
    GameEventStorage ges;
    const Paid paid = pay(p, spell, ges, Pay{.alt = true});
    ASSERT_TRUE(paid.response.paid());
    EXPECT_TRUE(spell->isMutateCast());
    EXPECT_EQ(pool(p, "g"), 3) << "the mutate cost {2}{G} was charged, not the normal {3}{G}";
    GameEventStorage undoGes;
    ASSERT_EQ(undoMana(p, undoGes), Response::RespOk);
    EXPECT_FALSE(spell->isMutateCast());
    EXPECT_EQ(pool(p, "g"), 6);
}

TEST_F(T8849PlayAndLookTest, TheGraveyardMutateSpellMergesOverTheHostAndUndoSeparatesThem)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *host = put(p, "Test Host");
    ASSERT_NE(host, nullptr);
    CAST_FROM_GRAVE(spell, p);
    spell->setMutateCast(true);
    p->addArrow(new Server_Arrow(game->generateArrowId(), spell, host, color(), 3, 3));
    const int spellId = spell->getId();
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    answer(p, 0);
    EXPECT_TRUE(host->isMerged());
    EXPECT_EQ(host->getMergedTop(), 1);
    EXPECT_EQ(zone(p, ZoneNames::TABLE)->getCards().size(), 1);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(p, undoGes), Response::RespOk);
    EXPECT_FALSE(host->isMerged());
    Server_Card *back = zone(p, ZoneNames::STACK)->getCard(spellId);
    ASSERT_NE(back, nullptr);
    EXPECT_TRUE(back->isMutateCast());
}

} // namespace

TEST(T8_849PlayAndLookStatics, MutateIsARunCastMode)
{
    EXPECT_TRUE(castModeIsRun(QStringLiteral("Mutate")));
}

TEST(T8_849PlayAndLookStatics, MayPlayValidSAMutateIsReadAndKeepsTheMode)
{
    const PlayPermissionStatic permission = PlayPermissionStatic::parse(ScriptAbility::parse(kMutatePermission));
    EXPECT_TRUE(permission.isSupported()) << permission.reasons.join(' ').toStdString();
    EXPECT_EQ(permission.castMode, QStringLiteral("Mutate"));
    EXPECT_TRUE(permission.coversZone(QStringLiteral("Graveyard")));
}

TEST(T8_849PlayAndLookStatics, MutateCostIsTheMutateCastModeAndOnlyThat)
{
    const CardScript script = CardScript::parse(QStringLiteral(
        "Name:Test Brokkos\nManaCost:2 B G U\nTypes:Legendary Creature Beast\nPT:6/6\nK:Mutate:2 UB G G\nK:Trample\n"));
    const QList<AlternativeCostStatic> alts = AlternativeCostStatic::forSpell(script.faces[0]);
    ASSERT_EQ(alts.size(), 1);
    EXPECT_TRUE(alts[0].mutate);
    EXPECT_TRUE(alts[0].isCastMode(QStringLiteral("Mutate")));
    EXPECT_FALSE(alts[0].isCastMode(QStringLiteral("Blitz")));
}

TEST(T8_849PlayAndLookStatics, WholeCardIsSupported)
{
    const CardScript script = CardScript::parse(QStringLiteral(
        "Name:Test Brokkos\nManaCost:2 B G U\nTypes:Legendary Creature Beast\nPT:6/6\nK:Mutate:2 UB G G\nK:Trample\n"
        "S:Mode$ Continuous | Affected$ Card.Self | MayPlay$ True | ValidSA$ Spell.Mutate | AffectedZone$ Graveyard | "
        "EffectZone$ Graveyard\n"));
    const FaceSupport support = checkSupport(script.faces[0]);
    EXPECT_FALSE(support.vetoed) << support.vetoReasons.join(' ').toStdString();
    for (const AbilitySupport &ability : support.abilities) {
        for (const QString &reason : ability.reasons) {
            EXPECT_FALSE(reason.contains(QStringLiteral("valid-sa"))) << reason.toStdString();
        }
    }
}
