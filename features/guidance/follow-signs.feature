@routing @guidance
Feature: Following signs across consecutive forks

    Background:
        Given the profile "car"
        Given a grid size of 20 meters

    Scenario Outline: Only group forks when the sign distinguishes both choices
        Given the node map
            """
                            g

                         c  d   e
            a         b

                            f
            """
        And the ways
            | nodes | highway | oneway | name         | destination | destination:to |
            | ab    | primary | yes    | Airport Road |             |                |
            | bc    | primary | yes    |              | Terminal 2  |                |
            | bf    | primary | yes    |              | Terminal 1  |                |
            | cde   | primary | yes    |              | Terminal 2  |                |
            | cg    | primary | yes    |              | <other>     | <indirect>     |

        When I route I should get
            | from | to | turns                                            | destinations                       | follow_signs |
            | a    | e  | depart,fork slight left,fork slight right,arrive | ,Terminal 2,Terminal 2,Terminal 2 | <group>      |

        Examples:
            | other                 | indirect   | group |
            | Terminal 3            |            | ,2,,  |
            | Terminal 2            |            | ,,,   |
            | terminal 2            |            | ,,,   |
            |                       |            | ,,,   |
            | Terminal 3;Terminal 2 |            | ,,,   |
            | Terminal 3            | Terminal 2 | ,,,   |

    Scenario: A signed approach supplies the destination for a fork only on that approach
        Given the node map
            """
                            g

                         c  d   e
            a         b

                            f
            """
        And the ways
            | nodes | highway | oneway | name         | destination |
            | ab    | primary | yes    | Airport Road |             |
            | bc    | primary | yes    |              | Terminal 2  |
            | bf    | primary | yes    |              | Terminal 1  |
            | cde   | primary | yes    |              |             |
            | cg    | primary | yes    |              | Terminal 3  |
        And the relations
            | type             | way:from | node:intersection | way:to | destination |
            | destination_sign | bc       | c                 | cde    | Terminal 2  |

        When I route I should get
            | from | to | turns                                            | destinations            | follow_signs |
            | a    | e  | depart,fork slight left,fork slight right,arrive | ,Terminal 2,Terminal 2, | ,2,,         |
            | d    | e  | depart,arrive                                    | ,                       | ,            |
        When I check the signed fork group from a to e in FlatBuffers

    Scenario: The same outgoing road has different signs on different approaches
        Given the node map
            """
                    e
                    |
            a---x---b---y---c
                    |
                    d
            """
        And the ways
            | nodes | highway | name  | oneway | destination |
            | axb   | primary | West  | yes    |             |
            | cyb   | primary | East  | yes    |             |
            | bd    | primary | South | yes    | Town        |
            | be    | primary | North | yes    |             |
        And the relations
            | type             | way:from | node:intersection | way:to | destination | destination:ref |
            | destination_sign | axb      | b                 | bd     | Centre      | A1              |
            | destination_sign | cyb      | b                 | bd     | Old Town    |                 |

        When I route I should get
            | from | to | destinations       | follow_signs |
            | a    | d  | ,A1: Centre,Town   | ,,           |
            | c    | d  | ,Old Town,Town     | ,,           |
            | b    | d  | Town,Town          | ,            |

    Scenario: Conflicting signs must not produce a grouping hint
        Given the node map
            """
                            g

                         c  d   e
            a         b

                            f
            """
        And the ways
            | nodes | highway | oneway | name         | destination |
            | ab    | primary | yes    | Airport Road |             |
            | bc    | primary | yes    |              | Terminal 2  |
            | bf    | primary | yes    |              | Terminal 1  |
            | cde   | primary | yes    |              | Terminal 2  |
            | cg    | primary | yes    |              | Terminal 3  |
        And the relations
            | type             | way:from | way:to | destination |
            | destination_sign | bc       | cg     | Terminal 4  |
            | destination_sign | bc       | cg     | Terminal 2  |

        When I route I should get
            | from | to | destinations                       | follow_signs |
            | a    | e  | ,Terminal 2,Terminal 2,Terminal 2 | ,,,          |

    Scenario: Keep indirect names separate from direct destinations
        Given the node map
            """
            a b
            c d
            e f
            g h
            """
        And the ways
            | nodes | oneway | destination | destination:to | destination:to:forward | destination:to:backward |
            | ab    | yes    | Junction    | Berlin;Hamburg |                        |                         |
            | cd    | -1     |             | Berlin         | Paris                  | Bremen                  |
            | ef    | yes    |             | Berlin         | Paris                  | Bremen                  |
            | gh    | yes    | Junction    |                |                        | Bremen                  |

        When I check destination signs in JSON and FlatBuffers
            | from | to | destinations | destination_names | destination_names_to |
            | a    | b  | Junction     | ["Junction"]      | ["Berlin","Hamburg"] |
            | d    | c  |              |                   | ["Bremen"]           |
            | e    | f  |              |                   | ["Paris"]            |
            | g    | h  | Junction     | ["Junction"]      |                      |

    Scenario: A sign without an approach applies to all approaches at its intersection
        Given the node map
            """
                    e
                    |
            a---x---b---y---c
                    |
                    d
            """
        And the ways
            | nodes | highway | name  | oneway |
            | axb   | primary | West  | yes    |
            | cyb   | primary | East  | yes    |
            | bd    | primary | South | yes    |
            | be    | primary | North | yes    |
        And the relations
            | type             | node:intersection | node:to | destination |
            | destination_sign | b                 | d       | Centre      |

        When I route I should get
            | from | to | destinations | follow_signs |
            | a    | d  | ,Centre,     | ,,           |
            | c    | d  | ,Centre,     | ,,           |
            | c    | e  | ,,           | ,,           |
            | b    | d  | ,            | ,            |
