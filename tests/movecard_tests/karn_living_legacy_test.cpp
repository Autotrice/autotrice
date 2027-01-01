/** @file karn_living_legacy_test.cpp
 *  @brief Chains that start with a ChooseNumber link, run from the real card scripts.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mana.h"
#include "game/server_player.h"
#include "movecard_test_fixture.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QList>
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
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/choose_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

/// Returns the lowest number unless the test queued draws: then each call takes the next one, so a number drawn
/// twice by mistake is visible as a different value.
class QuietRng : public RNG_Abstract
{
public:
    QList<unsigned int> queued;
    unsigned int rand(int min, int) override
    {
        return queued.isEmpty() ? static_cast<unsigned int>(min) : queued.takeFirst();
    }
};

using movecard_test::QuietUserInterface;

using movecard_test::ScriptedServer;

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"karn", "Name:Karn, Living Legacy\n"
             "ManaCost:4\n"
             "Types:Legendary Planeswalker Karn\n"
             "Loyalty:4\n"
             "A:AB$ Token | Cost$ AddCounter<1/LOYALTY> | Planeswalker$ True | TokenTapped$ True | TokenScript$ "
             "c_a_powerstone | TokenOwner$ You | SpellDescription$ Create a tapped Powerstone token. (It's an artifact "
             "with \"{T}: Add {C}. This mana can't be spent to cast a nonartifact spell.\")\n"
             "A:AB$ ChooseNumber | Cost$ SubCounter<1/LOYALTY> | Planeswalker$ True | Defined$ You | ChooseAnyNumber$ "
             "True | ListTitle$ amount of mana to pay | SubAbility$ DBDig | SpellDescription$ Pay any amount of mana. "
             "Look at that many cards from the top of your library, then put one of those cards into your hand and the "
             "rest on the bottom of your library in a random order.\n"
             "SVar:DBDig:DB$ Dig | DigNum$ Y | ChangeNum$ 1 | RestRandomOrder$ True | UnlessCost$ Y | UnlessPayer$ You "
             "| UnlessSwitched$ True\n"
             "A:AB$ Effect | Cost$ SubCounter<7/LOYALTY> | Planeswalker$ True | Ultimate$ True | AILogic$ Always | "
             "Stackable$ False | Name$ Emblem — Karn, Living Legacy | Image$ emblem_karn_living_legacy | Duration$ "
             "Permanent | Abilities$ KarnPing | SpellDescription$ You get an emblem with \"Tap an untapped artifact "
             "you control: This emblem deals 1 damage to any target.\"\n"
             "SVar:KarnPing:AB$ DealDamage | Cost$ tapXType<1/Artifact> | ActivationZone$ Command | ValidTgts$ Any | "
             "NumDmg$ 1\n"
             "SVar:PlayMain1:TRUE\n"
             "SVar:Y:Count$ChosenNumber\n"
             "DeckHas:Ability$Token & Type$Artifact\n"
             "DeckNeeds:Type$Artifact\n"
             "Oracle:[+1]: Create a tapped Powerstone token. (It's an artifact with \"{T}: Add {C}. This mana can't be "
             "spent to cast a nonartifact spell.\")\\n[-1]: Pay any amount of mana. Look at that many cards from the "
             "top of your library, then put one of those cards into your hand and the rest on the bottom of your "
             "library in a random order.\\n[-7]: You get an emblem with \"Tap an untapped artifact you control: This "
             "emblem deals 1 damage to any target.\"\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    deck.addCard("Karn, Living Legacy", "main");
    return deck.writeToString_Native().toStdString();
}

class KarnGame : public ::testing::Test
{
public:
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
        // Prefer the real Forge script so the test pins the actual card; the inline copy (the same text) is the
        // fallback where the cards folder isn't available.
        const QByteArray folder = qgetenv("FORGE_CARDSFOLDER");
        if (!folder.isEmpty()) {
            QFile file(QDir(QString::fromLocal8Bit(folder)).filePath("k/karn_living_legacy.txt"));
            if (file.open(QIODevice::ReadOnly | QIODevice::Text)) {
                server.library.addScript("karn", QString::fromUtf8(file.readAll()));
            }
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

    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }

    Response::ResponseCode answer(unsigned option, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(pendingId());
        cmd.add_option(option);
        ResponseContainer rc(0);
        return players[0]->cmdPromptResponse(cmd, rc, ges);
    }

    /// Puts @p count bears in the first player's hand (the opening hand isn't drawn here).
    void fillHand(int count)
    {
        for (int i = 0; i < count; ++i) {
            const QList<Server_Card *> cards = zone(players[0], ZoneNames::DECK)->getCards();
            int index = 0;
            while (index < cards.size() && cards[index]->getName() != QLatin1String("Test Bear")) {
                ++index;
            }
            ASSERT_LT(index, cards.size());
            CardToMove move;
            move.set_card_id(index);
            GameEventStorage ges;
            ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::DECK), {&move},
                                           zone(players[0], ZoneNames::HAND), 0, 0),
                      Response::RespOk);
        }
    }

    static QString noticeText(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }
};

int handSize(Server_Player *p)
{
    return p->getZones().value(ZoneNames::HAND)->getCards().size();
}

int bears(Server_Player *p)
{
    return p->getZones().value(ZoneNames::TABLE)->getCards().size();
}

int graveyardSize(Server_Player *p)
{
    return p->getZones().value(ZoneNames::GRAVE)->getCards().size();
}

/// Casts @p name, picks @p number on the ChooseNumber prompt and returns the response of the pick; the notice of a
/// refusal is left in @p notice.
Response::ResponseCode runWithPick(KarnGame &t, Server_Card *spell, unsigned number, std::string &notice)
{
    GameEventStorage ges;
    const auto code = KarnGame::resolve(t.players[0], spell, ges);
    notice = KarnGame::noticeText(ges).toStdString();
    if (code != Response::RespOk || !t.game->getPendingResolve()) {
        return code;
    }
    GameEventStorage picked;
    Command_PromptResponse cmd;
    cmd.set_prompt_id(t.pendingId());
    if (t.game->getPendingResolve()->spec.kind == PromptSpec::PickAmounts) {
        cmd.add_amount(int(number));
    } else {
        cmd.add_option(number);
    }
    ResponseContainer rc(0);
    const auto answered = t.players[0]->cmdPromptResponse(cmd, rc, picked);
    notice += KarnGame::noticeText(picked).toStdString();
    return answered;
}

TEST_F(KarnGame, MinusAbilityAsksForTheAmountOfMana)
{
    startGame();
    Server_Card *karn = put(players[0], "Karn, Living Legacy");
    ASSERT_NE(karn, nullptr);
    {
        GameEventStorage enter;
        game->applyEnterReplacements(enter);
    }
    Command_ActivateAbility act;
    act.set_card_id(karn->getId());
    act.set_ability_index(1);
    act.set_pay_cost(false);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdActivateAbility(act, rc, ges), Response::RespOk);
    Server_Card *token = zone(players[0], ZoneNames::STACK)->getCards().last();
    GameEventStorage g2;
    // The ChooseAnyNumber link resolves (no "resolve it by hand" refusal) and asks for the amount.
    EXPECT_EQ(resolve(players[0], token, g2), Response::RespOk);
    EXPECT_TRUE(noticeText(g2).isEmpty()) << noticeText(g2).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::PickAmounts);
}

TEST_F(KarnGame, PayingTheAmountDigsThatManyCardsAndUndoPutsThemBack)
{
    startGame();
    Server_Card *karn = put(players[0], "Karn, Living Legacy");
    ASSERT_NE(karn, nullptr);
    {
        GameEventStorage enter;
        game->applyEnterReplacements(enter);
    }
    Command_ActivateAbility act;
    act.set_card_id(karn->getId());
    act.set_ability_index(1);
    act.set_pay_cost(false);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdActivateAbility(act, rc, ges), Response::RespOk);
    Server_Card *token = zone(players[0], ZoneNames::STACK)->getCards().last();
    const int colorless = ManaTapper::counterIdFor(players[0], QLatin1Char('C'));
    ASSERT_GE(colorless, 0);
    ASSERT_TRUE(players[0]->getCounters().value(colorless)->setCount(3));
    const int hand = handSize(players[0]);
    const int library = zone(players[0], ZoneNames::DECK)->getCards().size();
    GameEventStorage g2;
    ASSERT_EQ(resolve(players[0], token, g2), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::PickAmounts);

    // Pick 2: the payment is asked next, and paying lets the Dig happen.
    GameEventStorage picked;
    Command_PromptResponse pick;
    pick.set_prompt_id(pendingId());
    pick.add_amount(2);
    ResponseContainer prc(0);
    ASSERT_EQ(players[0]->cmdPromptResponse(pick, prc, picked), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the payer is asked once the number is known";
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::UnlessPay);
    GameEventStorage paid;
    ASSERT_EQ(answer(0, paid), Response::RespOk); // pay {2}

    // Dig result: with two cards looked at, one is chosen for the hand.
    for (int guard = 0; game->getPendingResolve() && guard < 4; ++guard) {
        GameEventStorage next;
        ASSERT_EQ(answer(0, next), Response::RespOk);
    }
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[0]->getCounters().value(colorless)->getCount(), 1);
    EXPECT_EQ(handSize(players[0]), hand + 1);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), library - 1);

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), hand);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), library);
    EXPECT_EQ(players[0]->getCounters().value(colorless)->getCount(), 3);
}

} // namespace
