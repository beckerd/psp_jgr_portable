"""Setup-time lighting is reserved for non-skater characters.

Skaters and world models keep the source material/vertex RGB. A source archive can also
contain effects or vehicles, so belonging to ENEMY/PLAYER is not sufficient.
This policy is shared by the device recipe writer and host JGC exporters.
It does not disable authored runtime lighting or alter texture pixels.
"""

PEOPLE_BODIES = frozenset(('047_people1dat.bin', '049_people2dat.bin',
                          '051_people3dat.bin', '053_people5dat.bin'))
ENEMY_BODIES = {
    '001_keikandat.bin': ('Police', 'PoliceLow'),
    '003_kidoutaidat.bin': ('RiotPolice', 'RiotPoliceB', 'RiotPoliceLow', 'RiotPoliceBLow'),
    '005_inudat.bin': ('Dog', 'DogLow'),
    '007_killerdat.bin': ('Killer', 'KillerLow', 'scene_killer'),
    '009_bombdat.bin': ('Bomb', 'Bomb5', 'BombLow', 'Bomb5Low'),
    '011_kairikidat.bin': ('Kairiki', 'KairikiLow', 'kairiki_body0', 'kairiki_body1',
                           'kairiki_low0', 'kairiki_low1'),
    '013_paradat.bin': ('Para', 'ParaLow'),
    '015_rocketdat.bin': ('Rocket', 'Rocket24B', 'Rocket8A', 'Rocket8B'),
    '017_firedat.bin': ('Fire', 'Fire9', 'FireLow', 'Fire9Low'),
    # Nodes 0..6 are the motorcycle; 7..13 are the mounted officer.
    '023_bikedat.bin': ('Bike', 'BikeLow'),
    '031_sniperdat.bin': ('Sniper', 'SniperLow'),
    '033_onisimadat.bin': ('Onishima', 'OnishimaLow'),
    '035_tabandat.bin': ('Taban', 'TabanLow'),
    '037_denkidat.bin': ('Denki', 'DenkiLow'),
}


def character_bake(source, model, bone=None):
    name = str(source).replace('\\', '/').rsplit('/', 1)[-1]
    if name == '023_bikedat.bin' and model in ('Bike','BikeLow') and bone is not None:
        return bone >= 7
    return name in PEOPLE_BODIES or model in ENEMY_BODIES.get(name, ())
