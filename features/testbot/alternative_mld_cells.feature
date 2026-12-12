@routing @testbot @alternative @with_mld
Feature: MLD alternatives inside shortcut cells

    Scenario Outline: Return <detour> inside a shortcut cell
        Given the profile "testbot"
        And the partition extra arguments "--threads 1 --small-component-size 1 --max-cell-sizes <cells>"

        And the node locations
            | node | id | lon       | lat     |
            | a    | 1  | -0.006    | 0       |
            | b    | 2  | -0.005    | 0       |
            | c    | 3  | -0.004    | 0       |
            | d    | 4  | -0.003    | 0       |
            | e    | 5  | -0.002    | 0       |
            | f    | 6  | -0.001    | 0       |
            | g    | 7  | 0         | 0       |
            | h    | 8  | 0.035     | 0       |
            | i    | 9  | 0.036     | 0       |
            | j    | 10 | 0.037     | 0       |
            | k    | 11 | 0.038     | 0       |
            | l    | 12 | 0.039     | 0       |
            | m    | 13 | 0.040     | 0       |
            | n    | 14 | 0.041     | 0       |
            | o    | 15 | 0.0116667 | <upper> |
            | p    | 16 | 0.0233333 | <upper> |
            | q    | 17 | 0.0116667 | <lower> |
            | r    | 18 | 0.0233333 | <lower> |
            | s    | 19 | -0.002    | 0.0007  |
            | t    | 20 | 0.037     | 0.0007  |

        # The slow links influence partition boundaries without appearing in either route.
        And the ways
            | nodes | highway | maxspeed |
            | ab    | primary |          |
            | bc    | primary |          |
            | cd    | primary |          |
            | de    | primary |          |
            | ef    | primary |          |
            | fg    | primary |          |
            | go    | primary |          |
            | op    | primary |          |
            | ph    | primary |          |
            | gq    | primary |          |
            | qr    | primary |          |
            | rh    | primary |          |
            | hi    | primary |          |
            | ij    | primary |          |
            | jk    | primary |          |
            | kl    | primary |          |
            | lm    | primary |          |
            | mn    | primary |          |
            | es    | primary | 1        |
            | sg    | primary | 1        |
            | ht    | primary | 1        |
            | tj    | primary | 1        |

        And the query options
            | alternatives | true |

        When I route I should get
            | from | to | route                                           | alternative                                     |
            | a    | n  | ab,bc,cd,de,ef,fg,go,op,ph,hi,ij,jk,kl,lm,mn,mn | ab,bc,cd,de,ef,fg,gq,qr,rh,hi,ij,jk,kl,lm,mn,mn |

        Examples:
            | detour                   | cells       | upper | lower  |
            | a slightly longer detour | 12,24,48,96 | 0     | -0.003 |
            | an equal-weight detour   | 4,8,16,32   | 0.002 | -0.002 |

    Scenario: Reject a detour that shares most of the shortest route
        Given the profile "testbot"
        And the partition extra arguments "--threads 1 --small-component-size 1 --max-cell-sizes 2,4,8,16"
        And the node locations
            | node | id | lon     | lat     |
            | a    | 1  | -0.006  | 0       |
            | b    | 2  | -0.003  | 0       |
            | c    | 3  | 0       | 0       |
            | d    | 4  | 0.0035  | 0       |
            | e    | 5  | 0.0065  | 0       |
            | f    | 6  | 0.0095  | 0       |
            | g    | 7  | 0.00175 | 0       |
            | h    | 8  | 0.00175 | -0.0007 |
        And the ways
            | nodes |
            | ab    |
            | bc    |
            | cg    |
            | gd    |
            | ch    |
            | hd    |
            | de    |
            | ef    |
        And the query options
            | alternatives | true |

        When I route I should get
            | from | to | routes | route               |
            | a    | f  | 1      | ab,bc,cg,gd,de,ef,ef |
            | f    | a  | 1      | ef,de,gd,cg,bc,ab,ab |

    Scenario: Keep the shortest route when the lower-level search runs out of steps
        Given the profile "testbot"
        And the partition extra arguments "--threads 1 --small-component-size 1 --max-cell-sizes 512,4096,32768"
        And the node locations
            | node | id    | lon     | lat |
            | a    |       | -0.006  | 0   |
            | b    | 13000 | 0.18897 | 0   |
        And a straight road with 6499 named segments from a to b
        And the query options
            | alternatives | true  |
            | steps        | false |
            | overview     | false |

        When I route I should get
            | from | to | code | routes |
            | a    | b  | Ok   | 1      |
            | b    | a  | Ok   | 1      |
