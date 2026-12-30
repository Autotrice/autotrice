/** @file link_expand_reentrant_test.cpp
 *  @brief #698: the first-phase link expansion (linkexpand::expandLink) run again on a resumed segment's context
 *         gives the links the first phase planned. Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/effects/link_expand.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr;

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

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"surge", "Name:Test Surge\nManaCost:3 G\nTypes:Sorcery\n"
              "A:SP$ Draw | Defined$ You | NumCards$ 1 | SubAbility$ DBScry\n"
              "SVar:DBScry:DB$ Scry | ScryNum$ 1 | SubAbility$ DBGain\n"
              "SVar:DBGain:DB$ GainLife | LifeAmount$ 3 | Optional$ True | SubAbility$ DBLose\n"
              "SVar:DBLose:DB$ LoseLife | Defined$ Opponent | LifeAmount$ 2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Surge", "main");
    for (int i = 0; i < 29; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

QStringList describe(const QList<rules::ScriptAbility> &links)
{
    QStringList out;
    for (const rules::ScriptAbility &link : links) {
        QString text = link.kind + QStringLiteral("$ ") + link.api;
        for (const auto &[key, value] : link.params) {
            text += QStringLiteral(" | ") + key + QStringLiteral("$ ") + value;
        }
        out.append(text);
    }
    return out;
}

class LinkExpandReentrantTest : public ::testing::Test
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

    void startGame(bool commander = false, bool automate = true)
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
                          .commanderRules = commander,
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

    static Response::ResponseCode
    answer(Server_Player *player, unsigned promptId, std::initializer_list<unsigned> options, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (unsigned o : options) {
            cmd.add_option(o);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    /// Casts Test Surge, takes the optional life gain and stops at the scry; returns the paused resolve.
    const resolvepause::PausedResolve *resolveToTheScry(Server_Card *&spell)
    {
        startGame();
        spell = put(players[0], "Test Surge", ZoneNames::STACK);
        GameEventStorage ges;
        EXPECT_EQ(resolve(players[0], spell, ges), Response::RespOk);
        const PendingResolve *gain = game->getPendingResolve();
        if (!gain || gain->paused) {
            ADD_FAILURE() << "expected the optional gain to be asked while planning";
            return nullptr;
        }
        EXPECT_EQ(answer(players[0], gain->promptId, {0}, ges), Response::RespOk);
        const PendingResolve *scry = game->getPendingResolve();
        if (!scry || !scry->paused || !scry->paused->resume) {
            ADD_FAILURE() << "expected the resolve to pause at the scry";
            return nullptr;
        }
        return scry->paused.get();
    }

    resolvesegment::SegmentContext resumedContext(Server_Card *spell, const rules::CardFace &face)
    {
        QList<Server_Player *> seated{players[0], players[1], players[2]};
        return resolvesegment::SegmentContext{.game = game,
                                              .caster = players[0],
                                              .library = server.library,
                                              .card = spell,
                                              .stack = zone(players[0], ZoneNames::STACK),
                                              .face = face,
                                              .players = seated,
                                              .hasCursor = true,
                                              .isResume = true};
    }
};

TEST_F(LinkExpandReentrantTest, AResumedSegmentExpandsTheSameLinksAsTheFirstPhase)
{
    Server_Card *spell = nullptr;
    const resolvepause::PausedResolve *paused = resolveToTheScry(spell);
    ASSERT_NE(paused, nullptr);
    const rules::CardFace face = paused->resume->face;
    const resolvesegment::SegmentContext seg = resumedContext(spell, face);
    GameEventStorage ges;

    PromptCursor prompts({{QStringLiteral("yes")}});
    linkexpand::ExpansionState state = linkexpand::resumeExpansion(seg, prompts, ges);
    linkexpand::expandLink(state, face.abilities.first(), 0);

    EXPECT_FALSE(state.halted) << prompts.refusal.toStdString();
    ASSERT_EQ(state.chain.size(), 4);
    EXPECT_EQ(describe(state.chain), describe(paused->resume->links));
}

TEST_F(LinkExpandReentrantTest, AResumedExpansionReadsItsOwnAnswers)
{
    Server_Card *spell = nullptr;
    const resolvepause::PausedResolve *paused = resolveToTheScry(spell);
    ASSERT_NE(paused, nullptr);
    const rules::CardFace face = paused->resume->face;
    const resolvesegment::SegmentContext seg = resumedContext(spell, face);
    GameEventStorage ges;

    PromptCursor declined({{QStringLiteral("no")}});
    linkexpand::ExpansionState no = linkexpand::resumeExpansion(seg, declined, ges);
    linkexpand::expandLink(no, face.abilities.first(), 0);
    ASSERT_EQ(no.chain.size(), 3);
    EXPECT_EQ(no.chain.at(2).api, QStringLiteral("LoseLife"));

    PromptCursor unanswered;
    linkexpand::ExpansionState asks = linkexpand::resumeExpansion(seg, unanswered, ges);
    linkexpand::expandLink(asks, face.abilities.first(), 0);
    EXPECT_TRUE(asks.halted);
    EXPECT_TRUE(unanswered.needed.valid);
}

TEST_F(LinkExpandReentrantTest, AResumedExpansionFindsSplicedSVars)
{
    Server_Card *spell = nullptr;
    const resolvepause::PausedResolve *paused = resolveToTheScry(spell);
    ASSERT_NE(paused, nullptr);
    rules::CardFace face = paused->resume->face;
    const QString spliced = face.svars.take(QStringLiteral("DBLose"));
    resolvesegment::SegmentContext seg = resumedContext(spell, face);
    seg.splicedSvars.insert(QStringLiteral("DBLose"), spliced);
    GameEventStorage ges;

    PromptCursor prompts({{QStringLiteral("yes")}});
    linkexpand::ExpansionState state = linkexpand::resumeExpansion(seg, prompts, ges);
    linkexpand::expandLink(state, face.abilities.first(), 0);

    EXPECT_EQ(describe(state.chain), describe(paused->resume->links));
}

} // namespace
