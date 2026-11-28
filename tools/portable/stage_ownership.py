"""Read the sector and placement portion shared by old and extended JRS1 banks."""
import struct


def placement_data(data):
    if len(data) < 32:
        raise ValueError('Truncated city ownership header')
    magic, stage, sectors, records, near, objects, _, _ = struct.unpack_from('<4s7I', data)
    end = 32 + 16*sectors + 32*records
    if magic != b'JRS1' or near > objects or end > len(data):
        raise ValueError('Invalid city ownership bank')
    if end == len(data):
        return data
    if stage != 6 or len(data) < end + 16:
        raise ValueError('Invalid city ownership trailer')
    tag, near_centers, far_centers, limit = struct.unpack_from('<4sIIf', data, end)
    if (tag != b'JGD1' or not 0 < near_centers <= near or not 0 < far_centers <= objects - near
            or limit != 3000.0
            or len(data) != end + 16 + 12*(near_centers + far_centers)):
        raise ValueError('Invalid building depth data')
    return data[:end]
