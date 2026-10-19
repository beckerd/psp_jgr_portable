"""Host audio build inputs: production decoders and payload-free table storage."""
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
TABLES = ('audio_mix_tables', 'audio_spatial_tables', 'smsb_tables',
          'reverb_parameters', 'player_sound_tables', 'world_audio_tables',
          'enemy_audio_tables', 'ptr_audio_channel_tables',
          'ptr_street_prop_audio', 'ptr_event_audio_tables')


def command(driver, executable, media_engine):
    flags = ['cc', '-std=c11', '-D_POSIX_C_SOURCE=200809L', '-O1', '-g',
             '-ffp-contract=off', '-fsanitize=address,undefined',
             '-fno-sanitize-recover=all', '-pthread', '-DJGR_DIAGNOSTICS=0',
             '-DJGR_PORTABLE_ASSETS=1', '-Ipsp/tests/audio_stubs', '-Ipsp/tests/stubs']
    # These audio registries have no pointer fixups. Give their static buffers
    # 32-bit virtual addresses for the production validator on a 64-bit host.
    flags += ['-DSOURCE_DATA_POINTER_ADDRESS(p)=((uintptr_t)(p)&0x3fffffffu)']
    if media_engine:
        flags += ['-DJGR_AUDIO_ME_TEST']
    sources = ['osb', 'smsb', 'adx', 'movie_voice', 'audio_job',
               'source_data_io', 'source_data_sections', 'source_data_pointers']
    sources += ['source_data_' + name for name in TABLES]
    return flags + [driver] + ['psp/src/' + name + '.c' for name in sources] + ['-lm', '-o', str(executable)]
