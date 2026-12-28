/** @file t8_308_zone_words_on_statics_and_effects_zone_p4_test.cpp
 *  @brief t8-308 (zone words, part 4): one pick across the caster's hand and command zone onto the battlefield, and
 *         remembered library cards moved to exile. Real Forge scripts are read from FORGE_CARDSFOLDER.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_gap_recorder.h"
#include "game/server_move_card_struct.h"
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/commands.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// The server code links against one shared RNG handle (the deck is shuffled when the game starts).
RNG_Abstract *rng = nullptr;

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
    {"squire", "Name:Test Squire\nManaCost:W\nTypes:Creature Human\nPT:1/1\n"},
    {"giant", "Name:Test Giant\nManaCost:5 R\nTypes:Creature Giant\nPT:6/6\n"},
    {"kin_pick", "Name:Test Kin Pick\nManaCost:G\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Hand,Command | "
                 "Destination$ Battlefield | ChangeType$ Creature.cmcLTX+YouOwn | RememberChanged$ True\n"
                 "SVar:X:Number$3\n"},
    {"peek_exile",
     "Name:Test Peek Exile\nManaCost:U\nTypes:Sorcery\nA:SP$ PeekAndReveal | PeekAmount$ 3 | "
     "NoPeek$ True | RememberRevealed$ True | SubAbility$ DBExile\nSVar:DBExile:DB$ ChangeZone | Origin$ Library | "
     "Destination$ Exile | Defined$ Remembered\n"},
};

/// The real Forge script of @p file ("n/next_of_kin.txt"), or an empty string (FORGE_CARDSFOLDER unset).
QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

/// Every reason a script's front face raises.
QStringList faceReasons(const QString &script)
{
    const rules::FaceSupport support = rules::checkSupport(rules::CardScript::parse(script).faces[0]);
    QStringList reasons = support.vetoReasons;
    for (const rules::AbilitySupport &ability : support.abilities) {
        reasons.append(ability.reasons);
    }
    return reasons;
}

QStringList linkReasons(const QString &line)
{
    const QMap<QString, QString> svars{{"X", "Number$3"}};
    return rules::checkAbilityLink(rules::ScriptAbility::parse(line), false, &svars);
}

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Kin Pick", "Test Peek Exile", "Test Squire", "Test Giant", "Next of Kin"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8_308ZoneWordsP4Test : public ::testing::Test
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
        const QString kin = realScript(QStringLiteral("n/next_of_kin.txt"));
        if (!kin.isEmpty()) {
            server.library.addScript("n/next_of_kin", kin.toUtf8().constData());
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
                          .commanderRules = true,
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
        keepAllOpeningHands(game);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to @p to and returns it.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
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

    static int count(Server_Player *player, const char *zoneName, const QString &cardName = {})
    {
        int n = 0;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            n += cardName.isEmpty() || card->getName() == cardName ? 1 : 0;
        }
        return n;
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

QString notices(const GameEventStorage &ges)
{
    QStringList out;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext)) {
            const Event_GameLogNotice &notice = event.GetExtension(Event_GameLogNotice::ext);
            out.append(QStringLiteral("%1: %2 %3")
                           .arg(notice.notice_type())
                           .arg(QString::fromStdString(notice.card_name()))
                           .arg(QString::fromStdString(notice.reason())));
        }
    }
    return out.join(QStringLiteral("\n"));
}

QString gaps(const Server_Game *game)
{
    QStringList out;
    for (const gaplog::GapRecord &record : game->gapRecorder().snapshot().gaps) {
        out.append(record.code + QStringLiteral(": ") + record.detail);
    }
    return out.join(QStringLiteral("\n"));
}

const QString kKinLine = QStringLiteral("DB$ ChangeZone | Origin$ Hand,Command | Destination$ Battlefield | "
                                        "ChangeType$ Creature.cmcLTX+YouOwn | RememberChanged$ True");

TEST(T8_308ZoneWordsP4Support, HandOrCommandPickToBattlefieldIsReadInEitherOrder)
{
    EXPECT_EQ(linkReasons(kKinLine), QStringList());
    QString swapped = kKinLine;
    swapped.replace("Hand,Command", "Command,Hand");
    EXPECT_EQ(linkReasons(swapped), QStringList());
}

TEST(T8_308ZoneWordsP4Support, OtherHandOrCommandShapesStayManual)
{
    for (const char *destination : {"Hand", "Exile", "Graveyard", "Library"}) {
        QString line = kKinLine;
        line.replace("Battlefield", destination);
        EXPECT_FALSE(linkReasons(line).isEmpty()) << destination;
    }
    for (const char *extra : {" | Tapped$ True", " | GainControl$ True", " | Shuffle$ True", " | AtRandom$ True",
                              " | AttachedTo$ Self", " | WithCountersType$ P1P1", " | DefinedPlayer$ Player",
                              " | Chooser$ Opponent", " | Imprint$ True", " | Hidden$ False"}) {
        EXPECT_FALSE(linkReasons(kKinLine + extra).isEmpty()) << extra;
    }
    QString graveyard = kKinLine;
    graveyard.replace("Hand,Command", "Graveyard,Command");
    EXPECT_FALSE(linkReasons(graveyard).isEmpty());
}

TEST(T8_308ZoneWordsP4Support, RealNextOfKinParsesFully)
{
    const QString script = realScript(QStringLiteral("n/next_of_kin.txt"));
    if (script.isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    EXPECT_EQ(faceReasons(script), QStringList());
}

TEST(T8_308ZoneWordsP4Support, RealRememberedLibraryExilesAreRead)
{
    for (const char *file : {"p/phyrexian_portal.txt", "p/portent_of_calamity.txt"}) {
        const QString script = realScript(QString::fromLatin1(file));
        if (script.isEmpty()) {
            GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
        }
        const QStringList reasons = faceReasons(script);
        EXPECT_FALSE(reasons.contains("zone:ChangeZone.Destination.Exile")) << file << reasons.join(", ").toStdString();
    }
}

class T8_308ZoneWordsP4Pick : public T8_308ZoneWordsP4Test
{
protected:
    /// Player 0's hand: a squire (mana value 1) and a giant (6); command zone: a commander bear (2) and a second
    /// bear that is no commander, which stands for an emblem and is never offered.
    Server_Card *handSquire = nullptr;
    Server_Card *commander = nullptr;

    void deal()
    {
        startGame();
        // The opening hand goes back, so the hand holds exactly the two cards put there below.
        while (!zone(players[0], ZoneNames::HAND)->getCards().isEmpty()) {
            CardToMove back;
            back.set_card_id(zone(players[0], ZoneNames::HAND)->getCards().first()->getId());
            GameEventStorage ges;
            ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::HAND), {&back},
                                           zone(players[0], ZoneNames::DECK), -1, 0),
                      Response::RespOk);
        }
        handSquire = put(players[0], "Test Squire", ZoneNames::HAND);
        put(players[0], "Test Giant", ZoneNames::HAND);
        commander = put(players[0], "Test Bear", ZoneNames::COMMAND);
        ASSERT_NE(commander, nullptr);
        commander->setCommander(true);
        // A second bear that is no commander (the command zone flags what moves into it, so clear it again).
        Server_Card *other = put(players[0], "Test Bear", ZoneNames::COMMAND);
        ASSERT_NE(other, nullptr);
        other->setCommander(false);
    }

    void pickByName(const QString &name)
    {
        ASSERT_NE(game->getPendingResolve(), nullptr);
        const auto &options = game->getPendingResolve()->spec.options;
        QStringList labels;
        int index = -1;
        for (int i = 0; i < options.size(); ++i) {
            labels.append(options[i].label);
            if (options[i].label == name) {
                index = i;
            }
        }
        labels.sort();
        EXPECT_EQ(labels, (QStringList{"Test Bear", "Test Squire"}));
        ASSERT_GE(index, 0);
        Command_PromptResponse pick;
        pick.set_prompt_id(game->getPendingResolve()->promptId);
        pick.add_option(index);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdPromptResponse(pick, rc, ges), Response::RespOk);
    }

    void castKinPick()
    {
        Server_Card *spell = put(players[0], "Test Kin Pick", ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << notices(ges).toStdString();
    }
};

TEST_F(T8_308ZoneWordsP4Pick, CommanderEntersFromCommandZoneAndUndoPutsItBack)
{
    deal();
    castKinPick();
    pickByName("Test Bear");
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1) << gaps(game).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::COMMAND, "Test Bear"), 1);
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(count(players[0], ZoneNames::COMMAND, "Test Bear"), 2);
}

TEST_F(T8_308ZoneWordsP4Pick, HandCardEntersAndUndoPutsItBack)
{
    deal();
    castKinPick();
    pickByName("Test Squire");
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Squire"), 1) << gaps(game).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::HAND, "Test Squire"), 0);
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Squire"), 0);
    EXPECT_EQ(count(players[0], ZoneNames::HAND, "Test Squire"), 1);
}

TEST_F(T8_308ZoneWordsP4Pick, RealNextOfKinOffersTheCommanderOrAHandCreature)
{
    if (realScript(QStringLiteral("n/next_of_kin.txt")).isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    deal();
    // The dying creature has mana value 6, so both the commander (2) and the squire (1) are lesser.
    Server_Card *host = put(players[0], "Test Giant", ZoneNames::TABLE);
    Server_Card *aura = put(players[0], "Next of Kin", ZoneNames::STACK);
    ASSERT_NE(host, nullptr);
    ASSERT_NE(aura, nullptr);
    ASSERT_EQ(arrow(players[0], aura, host), Response::RespOk);
    GameEventStorage cast;
    ASSERT_EQ(resolve(players[0], aura, cast), Response::RespOk) << notices(cast).toStdString();

    CommandContainer container;
    container.set_game_id(1);
    Command_MoveCard *move = container.add_game_command()->MutableExtension(Command_MoveCard::ext);
    move->set_start_player_id(players[0]->getPlayerId());
    move->set_start_zone(ZoneNames::TABLE);
    move->mutable_cards_to_move()->add_card()->set_card_id(host->getId());
    move->set_target_player_id(players[0]->getPlayerId());
    move->set_target_zone(ZoneNames::GRAVE);
    ResponseContainer rc(0);
    GameEventStorage died;
    ASSERT_EQ(players[0]->processGameCommand(container.game_command(0), rc, died), Response::RespOk);
    died.sendToGame(game);
    Server_Card *offer = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
        offer = card->isOfferedTrigger() ? card : offer;
    }
    ASSERT_NE(offer, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk) << notices(ges).toStdString();
    pickByName("Test Bear");
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1) << gaps(game).toStdString();
}

TEST_F(T8_308ZoneWordsP4Test, RememberedLibraryCardsAreExiledAndUndoPutsThemBack)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Peek Exile", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    QStringList top;
    for (int i = 0; i < 3; ++i) {
        top.append(zone(players[0], ZoneNames::DECK)->getCards().at(i)->getName());
    }
    const int deckBefore = count(players[0], ZoneNames::DECK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << notices(ges).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::EXILE), 3) << gaps(game).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::DECK), deckBefore - 3);
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::EXILE), 0);
    ASSERT_EQ(count(players[0], ZoneNames::DECK), deckBefore);
    for (int i = 0; i < 3; ++i) {
        EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().at(i)->getName(), top[i]);
    }
}

} // namespace
