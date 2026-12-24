"""Exhaustively check finite chain shapes and single-head transitions."""
from itertools import product


def region(root, links):
    seen = set()
    while root is not None:
        if root in seen or root not in links:
            raise ValueError("cycle or missing node")
        seen.add(root)
        root = links[root]
    return seen


def valid(roots, links):
    covered = set()
    try:
        for root in roots:
            chain = region(root, links)
            if chain & covered:
                return False
            covered.update(chain)
    except ValueError:
        return False
    return covered == links.keys()


assert valid([None], {})
assert not valid([0], {0: 0})
assert not valid([0, 1], {0: 2, 1: 2, 2: None})
states = set()
for n in range(5):
    choices = [None, *range(n)]
    for root, *edges in product(choices, repeat=n + 1):
        links = dict(enumerate(edges))
        if not valid([root], links):
            continue
        states.add(bool(links))
        links[n] = root
        assert valid([n], links)
        head = n
        while head is not None:
            head = links.pop(head)
            assert valid([head], links)
        assert not links
assert states == {False, True}
