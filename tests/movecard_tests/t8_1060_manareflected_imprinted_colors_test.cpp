/** @file t8_1060_manareflected_imprinted_colors_test.cpp
 *  @brief t8-1060: ManaReflected api reading Valid$ Defined.Imprinted (Omnath, Locus of All): t8-1060: ManaReflected
 * api reading Valid$ Defined.Imprinted (Omnath, Locus of All) Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <memory>
#include <vector>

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

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"look", "Name:Test Look\nManaCost:U\nTypes:Sorcery\n"
             "A:SP$ PeekAndReveal | Defined$ You | NoReveal$ True | RememberPeeked$ True | SubAbility$ DBReveal\n"
             "SVar:DBReveal:DB$ PeekAndReveal | Defined$ You | NoPeek$ True | RevealOptional$ True | "
             "ImprintRevealed$ True | ConditionCheckSVar$ ColorAmount | ConditionSVarCompare$ GE3 | "
             "SubAbility$ DBMana\n"
             "SVar:DBMana:DB$ ManaReflected | Produced$ Combo | ReflectProperty$ Is | ColorOrType$ Color | "
             "Amount$ 3 | Valid$ Defined.Imprinted | ConditionDefined$ Imprinted | ConditionPresent$ Card | "
             "SubAbility$ DBMove\n"
             "SVar:DBMove:DB$ ChangeZone | Origin$ Library | Destination$ Hand | Defined$ Remembered | "
             "SubAbility$ DBCleanup\n"
             "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True | ClearImprinted$ True\n"
             "SVar:ColorAmount:Remembered$ChromaSource\n"},
    {"triple", "Name:Test Triple\nManaCost:1 B B G\nTypes:Creature Elemental\nPT:2/2\n"},
    {"double", "Name:Test Double\nManaCost:2 B G\nTypes:Creature Elemental\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Look", "main");
    deck.addCard("Test Triple", "main");
    deck.addCard("Test Double", "main");
    for (int i = 0; i < 27; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T81060ManareflectedImprintedColorsTest : public ::testing::Test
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

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    GameEventStorage ges0;
    std::vector<std::unique_ptr<GameEventStorage>> kept;
    QString lastNotices;

    static int pool(Server_Player *player, const QString &counterName)
    {
        for (const Server_Counter *c : player->getCounters()) {
            if (c->getName() == counterName) {
                return c->getCount();
            }
        }
        return 0;
    }

    static void topOfLibrary(Server_Player *player, const QString &name)
    {
        for (Server_CardZone *from : {zone(player, ZoneNames::HAND), zone(player, ZoneNames::DECK)}) {
            const QList<Server_Card *> cards = from->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    CardToMove move;
                    move.set_card_id(from == zone(player, ZoneNames::DECK) ? i : cards[i]->getId());
                    GameEventStorage ges;
                    ASSERT_EQ(player->moveCard(ges, from, {&move}, zone(player, ZoneNames::DECK), 0, 0),
                              Response::RespOk);
                    return;
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
    }

    /// Answers every pending prompt from its own spec: the minimum number of options for a pick (the first listed
    /// ones: a card look needs none, "reveal" is first of a confirm), @p split for a divide. Returns 0 when the
    /// resolve finished, else 1000000 * prompts answered + 10000 * response code + 100 * options + prompt kind.
    int answerAll(Server_Player *player, bool reveal, std::initializer_list<int> split)
    {
        int answered = 0;
        while (game->getPendingResolve() && answered < 8) {
            const PromptSpec spec = game->getPendingResolve()->spec;
            Command_PromptResponse cmd;
            cmd.set_prompt_id(game->getPendingResolve()->promptId);
            if (spec.kind == PromptSpec::Divide) {
                for (int a : split) {
                    cmd.add_amount(a);
                }
            } else {
                const int picks = qMax(spec.min, spec.kind == PromptSpec::Confirm ? 1 : 0);
                for (int i = 0; i < picks; ++i) {
                    cmd.add_option(reveal ? i : spec.options.size() - 1);
                }
            }
            kept.push_back(std::make_unique<GameEventStorage>());
            ResponseContainer rc(0);
            const Response::ResponseCode code = player->cmdPromptResponse(cmd, rc, *kept.back());
            if (code != Response::RespOk) {
                lastNotices.clear();
                for (const auto &gec : kept.back()->getGameEventList()) {
                    if (gec->getGameEvent().HasExtension(Event_GameLogNotice::ext)) {
                        lastNotices += QString::fromStdString(
                            gec->getGameEvent().GetExtension(Event_GameLogNotice::ext).reason() + "|");
                    }
                }
                return 1000000 * (answered + 1) + 10000 * int(code) + 100 * int(spec.options.size()) + int(spec.kind);
            }
            ++answered;
        }
        return 0;
    }
};

TEST_F(T81060ManareflectedImprintedColorsTest, SupportCheck)
{
    const auto reasons = rules::checkAbilityLink(rules::ScriptAbility::parse(
        "DB$ ManaReflected | Produced$ Combo | ReflectProperty$ Is | ColorOrType$ Color | Amount$ 3 | "
        "Valid$ Defined.Imprinted"));
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(",").toStdString();
    // Other reflected forms stay manual.
    EXPECT_FALSE(rules::checkAbilityLink(
                     rules::ScriptAbility::parse("DB$ ManaReflected | Produced$ Combo | ReflectProperty$ Is | "
                                                 "ColorOrType$ Color | Valid$ Defined.Self"))
                     .isEmpty());
    EXPECT_FALSE(
        rules::checkAbilityLink(rules::ScriptAbility::parse("DB$ ManaReflected | ColorOrType$ Type")).isEmpty());
}

TEST_F(T81060ManareflectedImprintedColorsTest, ThreeColouredSymbolsAddThreeManaInItsColours)
{
    startGame();
    topOfLibrary(players[0], "Test Triple");
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Look", ZoneNames::STACK), ges0), Response::RespOk);
    ASSERT_EQ(answerAll(players[0], true, {1, 2}), 0) << lastNotices.toStdString();
    EXPECT_EQ(pool(players[0], "b") + pool(players[0], "g"), 3);
    EXPECT_EQ(pool(players[0], "b"), 1);
    EXPECT_EQ(pool(players[0], "g"), 2);
    EXPECT_EQ(pool(players[0], "w") + pool(players[0], "u") + pool(players[0], "r"), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().last()->getName(), "Test Triple");
    ASSERT_EQ(undoResolve(players[0], ges0), Response::RespOk);
    EXPECT_EQ(pool(players[0], "b") + pool(players[0], "g"), 0);
}

TEST_F(T81060ManareflectedImprintedColorsTest, TwoColouredSymbolsRevealNothingAndAddNoMana)
{
    startGame();
    topOfLibrary(players[0], "Test Double");
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Look", ZoneNames::STACK), ges0), Response::RespOk);
    ASSERT_EQ(answerAll(players[0], true, {1, 2}), 0) << lastNotices.toStdString();
    EXPECT_EQ(pool(players[0], "b") + pool(players[0], "g") + pool(players[0], "w") + pool(players[0], "u") +
                  pool(players[0], "r"),
              0);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().last()->getName(), "Test Double");
    ASSERT_EQ(undoResolve(players[0], ges0), Response::RespOk);
    EXPECT_EQ(pool(players[0], "b") + pool(players[0], "g"), 0);
}

} // namespace
