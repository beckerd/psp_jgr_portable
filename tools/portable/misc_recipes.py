"""Native miscellaneous source formats; no converted data in this catalog."""
def recipes():
    names=('gamehud.bin','spraydigits.bin','tabanfx.bin','failurehud.bin','policehud.bin',
           'finaltagmask.bin','finalcoll.bin','finalbosscoll.bin','finalcollapse.bin','garageshadow.bin','skatetrails.bin','enemyaudio.bin')
    names+=tuple(f'rivaltag{i}.bin' for i in range(5))
    names+=('playershadows.bin','playershadowproxy.bin')+tuple(f'shadows{i}.bin' for i in (1,2,3,4,5,6))
    names+=tuple(f'cityshadowlod{i}.bin' for i in (1,2,5))
    names+=('source_data_player_fsca.jsd','source_data_smsb_tables.jsd','rival_priority.bin','skaterlights.bin')
    return {name:(70,'decompile/extracted/1ST_READ.BIN',(0,0,0,0)) for name in names}


def extract_rival_priority(executable, output):
    with executable.open('rb') as stream:
        stream.seek(0x8c182b98 - 0x8c010000)
        table = stream.read(20 * 4)
    if len(table) != 20 * 4:
        raise ValueError('Truncated PLAY contact priority table')
    output.write_bytes(table)


if __name__ == '__main__':
    import argparse
    from pathlib import Path
    parser = argparse.ArgumentParser(description='Extract the PLAY contact priority table')
    parser.add_argument('executable', type=Path)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    extract_rival_priority(args.executable, args.output)
