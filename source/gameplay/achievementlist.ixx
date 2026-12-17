module;

#include <common.hxx>
#include <span>

export module achievementlist;

import engine;

// The names and descriptions of the Xbox 360 version, in the five languages it has them in. The game's fonts are
// Windows-1252, so premake5.lua has this file's UTF-8 text compiled to that.
static_assert(sizeof("é") == 2);

// In the order of loc_language.
static constexpr size_t nLanguages = 5;

export struct AchievementText
{
    const char* szName;
    const char* szDescription;
    // While locked, where the console words it differently.
    const char* szLockedDescription = nullptr;
};

export struct Achievement
{
    const char* szId;
    std::array<AchievementText, nLanguages> aTexts;
    bool bUnlocked = false;
};

static constexpr const char* aUnlockedTitles[nLanguages]
{
    "Achievement Unlocked", "Succès déverrouillé", "Erfolg freigeschaltet", "Obiettivo sbloccato", "Logro desbloqueado"
};

// Not in the console's texts, which its dashboard showed.
export struct PageText
{
    const char* szTitle;
    const char* szUnlocked;
    const char* szLocked;
    const char* szReset;
    const char* szAskReset;
};

static constexpr PageText aPageTexts[nLanguages]
{
    { "Achievements", "Unlocked", "Locked", "Reset Achievements",
        "Are you sure you want to reset every achievement?" },
    { "Succès", "Déverrouillé", "Verrouillé", "Réinitialiser les succès",
        "Voulez-vous vraiment réinitialiser tous les succès ?" },
    { "Erfolge", "Freigeschaltet", "Gesperrt", "Erfolge zurücksetzen", "Wirklich alle Erfolge zurücksetzen?" },
    { "Obiettivi", "Sbloccato", "Bloccato", "Azzera obiettivi", "Vuoi davvero azzerare tutti gli obiettivi?" },
    { "Logros", "Desbloqueado", "Bloqueado", "Restablecer logros",
        "¿Seguro que quieres restablecer todos los logros?" },
};

export std::span<Achievement> AchievementList()
{
    static Achievement aAchievements[]
    {
        { "won_the_war",
            {{
                { "Won the War",
                    "Finished the Single Player Campaign",
                    "Complete the entire Single Player game on any difficulty setting" },
                { "A gagné la guerre",
                    "A terminé la campagne Solo",
                    "Terminez le jeu en Solo avec n'importe quel niveau de difficulté" },
                { "Hat den Krieg gewonnen",
                    "Hat die Einzelspieler-Kampagne beendet",
                    "Schaffen Sie den Einzelspieler-Modus in einem beliebigen Schwierigkeitsgrad" },
                { "Ha vinto la guerra",
                    "Completata la campagna giocatore singolo",
                    "Completata la campagna giocatore singolo a qualsiasi livello di difficoltà" },
                { "Ganó la guerra",
                    "Campaña individual terminada",
                    "Termina toda la campaña individual en cualquier dificultad" },
            }} },
        { "war_hardened",
            {{
                { "War Hardened",
                    "Finished the Single Player Campaign on Hardened or Veteran difficulty setting",
                    "Complete the entire Single Player game on Hardened or Veteran difficulty setting" },
                { "Aguerri", "A terminé la campagne Solo avec le niveau de difficulté Commando ou Vétéran" },
                { "Kriegserfahren",
                    "Hat den Einzelspieler-Modus auf 'Söldner' oder 'Veteran' geschafft",
                    "Schaffen Sie den Einzelspieler-Modus auf 'Söldner' oder 'Veteran'" },
                { "Combattente esperto",
                    "Completata la campagna giocatore singolo al livello di difficoltà Esperto o Veterano",
                    "Completata l'intera campagna giocatore singolo al livello di difficoltà Esperto o Veterano" },
                { "Curtido en combate",
                    "Campaña individual en dificultad Curtido o Veterano terminada",
                    "Termina toda la campaña individual en dificultad Curtido o Veterano" },
            }} },
        { "veteran_of_the_winter_war",
            {{
                { "Veteran of the Winter War", "Finished The Winter War on Veteran difficulty" },
                { "Vétéran de la Guerre hivernale",
                    "A terminé la Guerre hivernale avec le niveau de difficulté Vétéran" },
                { "Veteran des Kriegs im Winter", "Hat den Krieg im Winter auf 'Veteran' geschafft" },
                { "Veterano della guerra d'inverno",
                    "Completata la guerra d'inverno al livello di difficoltà Veterano" },
                { "La guerra de invierno", "La guerra de invierno terminada en dificultad Veterano" },
            }} },
        { "veteran_not_one_step_backwards",
            {{
                { "Veteran of Stalingrad '42", "Finished \"Not One Step Backwards!\" mission on Veteran difficulty" },
                { "Vétéran de Stalingrad 1942",
                    "A terminé la mission \"Ne reculez pas d'un seul pas !\" en difficulté Vétéran" },
                { "Veteran von Stalingrad '42",
                    "Hat die Mission 'Nicht einen Schritt zurück!' auf 'Veteran' geschafft" },
                { "Veterano di Stalingrado '42",
                    "Completata la missione \"Non un passo indietro!\" al livello di difficoltà Veterano" },
                { "Veterano de Stalingrado 42", "Misión \"¡Ni un paso atrás!\" terminada en dificultad Veterano" },
            }} },
        { "veteran_fortress_stalingrad",
            {{
                { "Veteran of Fortress Stalingrad", "Finished Fortress Stalingrad mission on Veteran difficulty" },
                { "Vétéran de Stalingrad",
                    "A terminé la mission \"Stalingrad, une vrai forteresse\" en difficulté Vétéran" },
                { "Veteran der Festung Stalingrad", "Hat die Festung Stalingrad auf 'Veteran' geschafft" },
                { "Veterano di Stalingrad",
                    "Completata la missione \"La fortezza di Stalingrado\" al livello di difficoltà Veterano" },
                { "Fortaleza Stalingrado", "Misión Fortaleza Stalingrado terminada en dificultad Veterano" },
            }} },
        { "veteran_el_alamein",
            {{
                { "Veteran of El Alamein", "Finished The Battle of El Alamein mission on Veteran difficulty" },
                { "Vétéran d'El Alamein", "A terminé la \"Bataille d'El Alamein\" en difficulté Vétéran" },
                { "Veteran von El-Alamein", "Hat die Schlacht von El-Alamein auf 'Veteran' geschafft" },
                { "Veterano di El Alamein",
                    "Completata la missione \"La battaglia di El Alamein\" al livello di difficoltà Veterano" },
                { "Veterano de El Alamein", "Misión La batalla de El Alamein terminada en dificultad Veterano" },
            }} },
        { "veteran_rommel",
            {{
                { "Veteran of Rommel's Last Stand", "Finished Rommel's Last Stand mission on Veteran difficulty" },
                { "Baroud d'honneur de Rommel",
                    "A terminé la mission \"Le baroud d'honneur de Rommel\" en difficulté Vétéran" },
                { "Veteran des letzten Gefechts", "Hat das letzte Gefecht auf 'Veteran' geschafft" },
                { "Veterano di Rommel",
                    "Completata la missione \"L'ultima resistenza di Rommel\" al livello di difficoltà Veterano" },
                { "Veterano de Rommel", "Misión La última batalla de Rommel terminada en dificultad Veterano" },
            }} },
        { "veteran_tank_squadrons",
            {{
                { "Veteran of The Tank Squadrons", "Finished The Tank Squadrons mission on Veteran difficulty" },
                { "Vétéran des Pelotons de chars",
                    "A terminé la mission \"Les pelotons de chars\" en difficulté Vétéran" },
                { "Veteran der Panzergeschwader", "Hat die Panzergeschwader auf 'Veteran' geschafft" },
                { "Veterano degli squadroni",
                    "Completata la missione \"Gli squadroni corazzati\" al livello di difficoltà Veterano" },
                { "Los escuadrones de tanques",
                    "Misión Los escuadrones de tanques terminada en dificultad Veterano" },
            }} },
        { "veteran_caen",
            {{
                { "Veteran of The Battle for Caen", "Finished The Battle for Caen mission on Veteran difficulty" },
                { "Vétéran de la bataille de Caen",
                    "A terminé la mission \"La bataille de Caen\" en difficulté Vétéran" },
                { "Veteran der Schlacht um Caen", "Hat die Schlacht um Caen auf 'Veteran' geschafft" },
                { "Veterano della battaglia di Caen",
                    "Completata la missione \"La battaglia di Caen\" al livello di difficoltà Veterano" },
                { "Veterano de La batalla de Caen", "Misión La batalla de Caen terminada en dificultad Veterano" },
            }} },
        { "veteran_d_day",
            {{
                { "Veteran of D-Day", "Finished D-Day mission on Veteran difficulty" },
                { "Vétéran du Jour J", "A terminé la mission \"Jour J\" en difficulté Vétéran" },
                { "Veteran des D-Day", "Hat den D-Day auf 'Veteran' geschafft" },
                { "Veterano del D-Day", "Completata la missione \"D-Day\" al livello di difficoltà Veterano" },
                { "Veterano de Día D", "Misión Día D terminada en dificultad Veterano" },
            }} },
        { "veteran_hill400",
            {{
                { "Veteran of Hill 400", "Finished Hill 400 mission on Veteran difficulty" },
                { "Vétéran de la Colline 400", "A terminé la mission \"Colline 400\" en difficulté Vétéran" },
                { "Veteran des Hügels", "Hat den Hügel auf 'Veteran' geschafft" },
                { "Veterano della collina 400",
                    "Completata la missione \"La collina 400\" al livello di difficoltà Veterano" },
                { "Veterano de Colina 400", "Misión Colina 400 terminada en dificultad Veterano" },
            }} },
        { "veteran_crossing_the_rhine",
            {{
                { "Veteran of Crossing the Rhine", "Finished Crossing the Rhine mission on Veteran difficulty" },
                { "Vétéran de La traversée du Rhin",
                    "A terminé la mission \"La traversée du Rhin\" en difficulté Vétéran" },
                { "Veteran der Rheinüberquerung", "Hat die Rheinüberquerung auf 'Veteran' geschafft" },
                { "Veterano del Reno",
                    "Completata la missione \"L'attraversamento del Reno\" al livello di difficoltà Veterano" },
                { "Veterano de Cruzando el Rin", "Misión Cruzando el Rin terminada en dificultad Veterano" },
            }} },
        { "completed_training",
            {{
                { "Completed Training", "Completed Basic Training", "Complete \"Red Army Training\" in Moscow" },
                { "A terminé l'entraînement",
                    "A terminé l'entraînement de base",
                    "A terminé \"l'entraînement de l'Armée Rouge\" à Moscou" },
                { "Training abgeschlossen",
                    "Grundausbildung abgeschlossen",
                    "Training der Roten Armee in Moskau abschließen" },
                { "Addestramento completato",
                    "Addestramento di base completato",
                    "Addestramento \"Armata Rossa\" a Mosca completato" },
                { "Instrucción terminada",
                    "Instrucción básica terminada",
                    "\"Instrucción del Ejército rojo\" terminada en Moscú" },
            }} },
    };
    return aAchievements;
}

static const Dvar* pLanguage = nullptr;

// English for the languages the console has no text for.
static size_t Language()
{
    const size_t nLanguage = pLanguage ? pLanguage->nValue : 0;
    return nLanguage < nLanguages ? nLanguage : 0;
}

export const AchievementText& TextOf(const Achievement& achievement)
{
    return achievement.aTexts[Language()];
}

export const char* UnlockedTitle()
{
    return aUnlockedTitles[Language()];
}

export const PageText& AchievementPageText()
{
    return aPageTexts[Language()];
}

class AchievementLanguage
{
public:
    AchievementLanguage()
    {
        WatchDvar("loc_language", [](Dvar* pDvar)
        {
            pLanguage = pDvar;
        });
    }
} AchievementLanguage;
