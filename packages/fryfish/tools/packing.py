"""How the networks travel: `Unpacker` in cpp/unpacker.h reads it back."""


def pack(groups):
    """Numbers in groups, as 32-bit words written as C++ does."""
    bits = []
    for group in groups:
        if not any(group):
            bits.append("1111")
            continue
        folded = [2 * v if v >= 0 else -2 * v - 1 for v in group]
        low = min(range(15), key=lambda k: sum((v >> k) + 1 + k for v in folded))
        bits.append(f"{low:04b}")
        for v in folded:
            bits.append("0" * (v >> low) + "1" + (f"{v & (1 << low) - 1:0{low}b}" if low else ""))
    stream = "".join(bits)
    stream += "0" * (-len(stream) % 32)
    return [f"0x{int(stream[i : i + 32], 2):08X}" for i in range(0, len(stream), 32)]
