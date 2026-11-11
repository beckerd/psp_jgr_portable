"""Setup-time lighting is reserved for character bodies and their faces.

World models keep the source material/vertex RGB. A source archive can also
contain effects or vehicles, so belonging to ENEMY/PLAYER is not sufficient.
This policy is shared by the device recipe writer and host JGC exporters.
It does not disable authored runtime lighting or alter texture pixels.
"""

PLAYER_BODIES = frozenset('''000_bisdat.bin 002_codedat.bin 004_conpodat.bin
006_corndat.bin 008_erekidat.bin 010_gojidat.bin 012_gumdat.bin 014_natdat.bin
018_plugdat.bin 020_potsdat.bin 022_recodat.bin 024_rival_lshockerdat.bin
026_rival_ntankdat.bin 028_rival_pjamdat.bin 030_rival_snpjamdat.bin
032_yoyodat.bin'''.split())
PEOPLE_BODIES = frozenset(('047_people1dat.bin', '049_people2dat.bin',
                          '051_people3dat.bin', '053_people5dat.bin'))
ENEMY_BODIES = {
    '001_keikandat.bin': ('Police', 'PoliceLow'),
    '003_kidoutaidat.bin': ('RiotPolice', 'RiotPoliceB', 'RiotPoliceLow', 'RiotPoliceBLow'),
    '005_inudat.bin': ('Dog', 'DogLow'),
    '007_killerdat.bin': ('Killer', 'KillerLow', 'scene_killer'),
    '009_bombdat.bin': ('Bomb', 'Bomb5', 'BombLow', 'Bomb5Low'),
    '011_kairikidat.bin': ('Kairiki', 'KairikiLow', 'kairiki_body0', 'kairiki_body1'),
    '013_paradat.bin': ('Para', 'ParaLow'),
    '015_rocketdat.bin': ('Rocket', 'Rocket24B', 'Rocket8A', 'Rocket8B'),
    '017_firedat.bin': ('Fire', 'Fire9', 'FireLow', 'Fire9Low'),
    # Nodes 0..6 are the motorcycle; 7..13 are the mounted officer.
    '023_bikedat.bin': ('Bike',),
    '031_sniperdat.bin': ('Sniper', 'SniperLow'),
    '033_onisimadat.bin': ('Onishima', 'OnishimaLow'),
    '035_tabandat.bin': ('Taban', 'TabanLow'),
    '037_denkidat.bin': ('Denki',),
    '039_rival1dat.bin': ('Rival1', 'Rival1Low'),
    '041_rival2dat.bin': ('Rival2', 'Rival2Low'),
    '043_rival3dat.bin': ('Rival3', 'Rival3Low'),
}


def character_bake(source, model, bone=None):
    name = str(source).replace('\\', '/').rsplit('/', 1)[-1]
    if name == '023_bikedat.bin' and model == 'Bike' and bone is not None:
        return bone >= 7
    return (name in PLAYER_BODIES or name in PEOPLE_BODIES or
            model in ENEMY_BODIES.get(name, ()))
