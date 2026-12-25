/** @file t5_sel_player_base_test.cpp
 *  @brief Player-base selectors handed to the player reader: a `ChoosePlayer`'s `Choices$` is judged and offered
 *         through PlayerSpec (the same reader as `Defined$` and `ValidPlayers$`), and a card selector names the
 *         player form it can't read instead of only its base. Made-up scripts.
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
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"pickmost", "Name:Test Pick Most Life\nManaCost:B\nTypes:Sorcery\n"
                 "A:SP$ ChoosePlayer | Defined$ You | Choices$ Player.withMostLife | Random$ True "
                 "| SubAbility$ DBGain\n"
                 "SVar:DBGain:DB$ GainLife | LifeAmount$ 2 | Defined$ ChosenPlayer\n"},
    {"pickopponent", "Name:Test Pick Opponent Life\nManaCost:B\nTypes:Sorcery\n"
                     "A:SP$ ChoosePlayer | Defined$ You | Choices$ Player.Opponent+lifeEQX | Random$ True "
                     "| SubAbility$ DBGain\n"
                     "SVar:DBGain:DB$ GainLife | LifeAmount$ 2 | Defined$ ChosenPlayer\n"},
    {"pickyou", "Name:Test Pick You\nManaCost:B\nTypes:Sorcery\n"
                "A:SP$ ChoosePlayer | Defined$ You | Choices$ You | Random$ True | SubAbility$ DBGain\n"
                "SVar:DBGain:DB$ GainLife | LifeAmount$ 2 | Defined$ ChosenPlayer\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Pick Most Life", "Test Pick Opponent Life", "Test Pick You"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 24; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class PlayerBaseTest : public ::testing::Test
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

    void startGame()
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
                          .automateCardEffects = true};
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

    void setLife(Server_Player *player, int life)
    {
        GameEventStorage ges;
        player->changeLife(life - player->getLifeTotal(), ges);
    }
};

#define CAST(spell, name, p)                                                                                           \
    Server_Card *spell = put(p, name, ZoneNames::STACK);                                                               \
    ASSERT_NE(spell, nullptr)

/// The reasons the support checker gives one effect line.
QStringList reasons(const char *line)
{
    return rules::checkAbilityLink(rules::ScriptAbility::parse(QString::fromLatin1(line)), false, nullptr, {}, false);
}

TEST_F(PlayerBaseTest, ChoosePlayerOffersTheMostLifePlayer)
{
    startGame();
    setLife(players[1], 45);
    CAST(spell, "Test Pick Most Life", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 47);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    // One resolve is one undo unit: the picked player's life gain goes back with it.
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 45);
}

TEST_F(PlayerBaseTest, ChoosePlayerKeepsTheOpponentBase)
{
    // The caster has the most life, but `Player.Opponent+lifeEQX` names the opponents tied for the highest life.
    startGame();
    setLife(players[0], 45);
    CAST(spell, "Test Pick Opponent Life", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 42);
    EXPECT_EQ(players[0]->getLifeTotal(), 45);
}

TEST_F(PlayerBaseTest, ChoosePlayerReadsTheYouBase)
{
    startGame();
    setLife(players[1], 45); // the other player would win a plain "highest life" pick
    CAST(spell, "Test Pick You", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 42);
    EXPECT_EQ(players[1]->getLifeTotal(), 45);
}

TEST_F(PlayerBaseTest, ChoosePlayerChoicesAreJudgedByPlayerSpec)
{
    for (const char *choices : {"Player", "Opponent", "Player.Opponent", "You", "Player.withMostLife",
                                "Player.withLowestLife",
                                "Player.Opponent+lifeEQX", "Player.IsCorrupted", "Player.controlsCreature.Creature"}) {
        const QByteArray line = QByteArray("DB$ ChoosePlayer | Defined$ You | Choices$ ") + choices;
        EXPECT_TRUE(reasons(line.constData()).isEmpty())
            << choices << ": " << reasons(line.constData()).join(',').toStdString();
    }
    // Forms that name a later link's target or a remembered set can't be offered up front, and a property no
    // player reader knows stays manual. The reason names the parameter that sent the form.
    for (const char *choices : {"Player.ThisTargetedPlayer", "Player.ChosenCardController"}) {
        const QByteArray line = QByteArray("DB$ ChoosePlayer | Defined$ You | Choices$ ") + choices;
        EXPECT_EQ(reasons(line.constData()),
                  QStringList{QStringLiteral("valid:ChoosePlayer.Choices.") + QString::fromLatin1(choices)})
            << choices;
    }
}

TEST_F(PlayerBaseTest, CardSelectorNamesThePlayerFormNotJustItsBase)
{
    // A player word handed to the card selector is one form, reported once as written: the property is the
    // "param" the reason names, not only the base.
    const rules::ValidSelector plain = rules::ValidSelector::parse(QStringLiteral("Player"));
    EXPECT_EQ(plain.unsupported, QStringList{QStringLiteral("Player")});
    const rules::ValidSelector enchanted = rules::ValidSelector::parse(QStringLiteral("Player.!EnchantedBy"));
    EXPECT_EQ(enchanted.unsupported, QStringList{QStringLiteral("Player.!EnchantedBy")});
    const rules::ValidSelector opponent = rules::ValidSelector::parse(QStringLiteral("Opponent.IsCorrupted+YouCtrl"));
    EXPECT_EQ(opponent.unsupported, QStringList{QStringLiteral("Opponent.IsCorrupted+YouCtrl")});
}

} // namespace
