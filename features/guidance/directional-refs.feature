@routing @guidance @names
Feature: Road references by direction of travel

    Scenario Outline: Directional road references override the shared reference independently
        Given the profile "<profile>"
        Given the node map
            """
            a---------b
            c---------d
            e---------f
            g---------h
            i---------j
            """

        And the ways
            | nodes | highway     | ref   | ref:forward | ref:backward |
            | ab    | residential | CA 74 | A 1;C 3     | B 2          |
            | cd    | residential |       | A 1         | B 2          |
            | ef    | residential | CA 74 | A 1         |              |
            | gh    | residential |       |             | B 2          |
            | ij    | residential | CA 74 |             | B 2          |

        When I route I should get
            | waypoints | ref               |
            | a,b       | A 1; C 3,A 1; C 3 |
            | b,a       | B 2,B 2           |
            | c,d       | A 1,A 1           |
            | d,c       | B 2,B 2           |
            | e,f       | A 1,A 1           |
            | f,e       | CA 74,CA 74       |
            | g,h       | ,                 |
            | h,g       | B 2,B 2           |
            | i,j       | CA 74,CA 74       |
            | j,i       | B 2,B 2           |

        Examples:
            | profile |
            | car     |
            | bicycle |
            | foot    |

    Scenario: A reverse one-way road uses its backward reference
        Given the profile "car"
        Given the node map
            """
            a---------b
            """

        And the ways
            | nodes | highway | oneway | ref   | ref:forward | ref:backward |
            | ab    | primary | -1     | CA 74 | A 1         | B 2          |

        When I route I should get
            | waypoints | ref     |
            | b,a       | B 2,B 2 |

    Scenario: Cardinal directions apply to the references for each direction
        Given the profile file "car" initialized with
            """
            profile.cardinal_directions = true
            """
        Given the node map
            """
            a---------b
            c---------d
            """

        And the ways
            | nodes | highway | ref   | ref:forward | ref:backward |
            | ab    | primary | CA 74 | A 1;C 3     | B 2          |
            | cd    | primary |       |             | B 2          |

        And the relations
            | type  | route | ref | direction | way:forward |
            | route | road  | 1   | east      | ab          |

        And the relations
            | type  | route | ref | direction | way:backward |
            | route | road  | 2   | west      | ab           |

        When I route I should get
            | waypoints | ref                           |
            | a,b       | A 1 $east; C 3,A 1 $east; C 3 |
            | b,a       | B 2 $west,B 2 $west           |
            | c,d       | ,                             |
            | d,c       | B 2,B 2                       |
