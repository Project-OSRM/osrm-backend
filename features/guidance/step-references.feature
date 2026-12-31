@routing @guidance
Feature: Road and exit references on route steps

    Background:
        Given the profile "car"

    Scenario: Preserve the display strings, order, and spelling of individual labels
        Given the node map
            """
            a b
            c d
            e f
            g h
            i j
            k l
            """

        And the ways
            | nodes | highway       | ref            | junction:ref |
            | ab    | motorway_link | I 71;US 50     | 03;12A       |
            | cd    | motorway_link | B 2; ;A 1;B 2  | North, East  |
            | ef    | motorway_link | A 10           |              |
            | gh    | motorway_link |                | 007          |
            | ij    | motorway_link |                |              |
            | kl    | motorway_link | ;              | ; ;          |

        When I check step references in JSON and FlatBuffers
            | from | to | ref             | refs                | exits       | exit_refs       |
            | a    | b  | I 71; US 50     | ["I 71","US 50"]    | 03; 12A     | ["03","12A"]    |
            | c    | d  | B 2; ; A 1; B 2 | ["B 2","A 1","B 2"] | North, East | ["North, East"] |
            | e    | f  | A 10            | ["A 10"]            |             |                 |
            | g    | h  |                 |                     | 007         | ["007"]         |
            | i    | j  |                 |                     |             |                 |

        When I check step references in JSON and FlatBuffers
            | from | to | refs | exit_refs |
            | k    | l  |      |           |

    Scenario: The road reference and exit label are independent of signed destinations
        Given the node map
            """
            a b
            """

        And the ways
            | nodes | oneway | ref | junction:ref | destination | destination:ref | destination:ref:to |
            | ab    | yes    | A 1 | 12           | Newport, KY | B 2             | C 3                |

        When I check step references in JSON and FlatBuffers
            | from | to | ref | refs    | exits | exit_refs | destinations     | destination_names | destination_refs | destination_refs_to |
            | a    | b  | A 1 | ["A 1"] | 12    | ["12"]    | B 2: Newport, KY | ["Newport, KY"]   | ["B 2"]          | ["C 3"]             |
