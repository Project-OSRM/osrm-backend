@routing @guidance
Feature: Destination Signs

    Background:
        Given the profile "car"

    Scenario: Car - route name assembly with destination signs
        Given the node map
          """
          a b
          c d
          e f
          g h
          i j
          k l
          m n
          o p
          q r
          s t
          u v
          """

        And the ways
          | nodes | name | ref | destination    | destination:ref | destination:street | oneway | #                                    |
          | ab    | AB   | E1  |                |                 |                    | yes    |                                      |
          | cd    | CD   |     | Berlin         |                 |                    | yes    |                                      |
          | ef    | EF   |     | Berlin         | A1              |                    | yes    |                                      |
          | gh    |      |     | Berlin         | A1              |                    | yes    |                                      |
          | ij    |      |     | Berlin         |                 |                    | yes    |                                      |
          | kl    | KL   | E1  | Berlin         | A1              |                    | yes    |                                      |
          | mn    | MN   |     | Berlin;Hamburg | A1;A2           |                    | yes    |                                      |
          | op    | OP   |     | Berlin;Hamburg | A1;A2           |                    | no     | mis-tagged destination: not a oneway |
          | qr    | QR   |     |                | A1;A2           |                    | yes    |                                      |
          | st    | ST   |     |                |                 | St Street          | yes    |                                      |
          | uv    | UV   |     | Berlin         |                 | St Street          | yes    |                                      |

        When I route I should get
          | from | to | route | destinations                                    | ref   | #                          |
          | a    | b  | AB,AB | ,                                               | E1,E1 |                            |
          | c    | d  | CD,CD | Berlin,Berlin                                   | ,     |                            |
          | e    | f  | EF,EF | A1: Berlin,A1: Berlin                           | ,     |                            |
          | g    | h  | ,     | A1: Berlin,A1: Berlin                           | ,     |                            |
          | i    | j  | ,     | Berlin,Berlin                                   | ,     |                            |
          | k    | l  | KL,KL | A1: Berlin,A1: Berlin                           | E1,E1 |                            |
          | m    | n  | MN,MN | A1, A2: Berlin, Hamburg,A1, A2: Berlin, Hamburg | ,     |                            |
          | o    | p  | OP,OP | ,                                               | ,     | guard against mis-tagging  |
          | q    | r  | QR,QR | A1, A2,A1, A2                                   | ,     |                            |
          | s    | t  | ST,ST | St Street,St Street                             | ,     |                            |
          | u    | v  | UV,UV | Berlin,Berlin                                   | ,     | city preferred over street |

    Scenario: Preserve signed names, direct route references and indirect route references separately
        Given the node map
          """
          a b
          c d
          e f
          g h
          i j
          k l
          m n
          o p
          q r
          s t
          """

        And the ways
          | nodes | name | oneway | destination         | destination:ref | destination:ref:to | destination:street | destination:ref:to:forward | destination:ref:to:backward |
          | ab    | Ramp | yes    | Chain Bridge;McLean | VA 123          |                    |                    |                            |                             |
          | cd    | Ramp | yes    | CA 87 South         |                 |                    |                    |                            |                             |
          | ef    | Ramp | yes    |                     | CA 87 South     |                    |                    |                            |                             |
          | gh    | Ramp | yes    |                     | CA 87 South     | I 280              |                    |                            |                             |
          | ij    | Ramp | yes    | Newport, KY; Dayton | A1; A2          | I 71               | Broadway           | I 75; I 275                | I 99                        |
          | kl    | Ramp | -1     |                     |                 | I 71               |                    | I 75                       | I 99                        |
          | mn    | Ramp | yes    |                     |                 |                    | Broadway           |                            |                             |
          | op    | Ramp | no     | Berlin              | A1              | A2                 |                    |                            |                             |
          | qr    | Ramp | yes    |                     |                 |                    |                    |                            |                             |
          | st    | Ramp | yes    |                     |                 |                    |                    |                            | I 99                        |

        When I check destination signs in JSON and FlatBuffers
          | from | to | destinations                 | destination_names         | destination_refs | destination_refs_to |
          | a    | b  | VA 123: Chain Bridge, McLean | ["Chain Bridge","McLean"] | ["VA 123"]       |                     |
          | c    | d  | CA 87 South                  | ["CA 87 South"]           |                  |                     |
          | e    | f  | CA 87 South                  |                           | ["CA 87 South"]  |                     |
          | g    | h  | CA 87 South                  |                           | ["CA 87 South"]  | ["I 280"]           |
          | i    | j  | A1, A2: Newport, KY, Dayton  | ["Newport, KY","Dayton"]  | ["A1","A2"]      | ["I 75","I 275"]    |
          | l    | k  |                              |                           |                  | ["I 99"]            |
          | m    | n  | Broadway                     | ["Broadway"]              |                  |                     |
          | o    | p  |                              |                           |                  |                     |
          | q    | r  |                              |                           |                  |                     |
          | s    | t  |                              |                           |                  |                     |
